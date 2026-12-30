// SPDX-License-Identifier: GPL-3.0-or-later
//
// reporter_link.c — the connection to FreeDV Reporter, qso.freedv.org, which
// lists the stations that are on the air with FreeDV. reporter.c says what is
// reported and when; this file carries it.
//
// The server speaks Socket.IO, version 4, over a WebSocket, over TLS. No library
// for the first two is on the radio, and little of them is needed, so they are
// done here, on GLib's sockets. Nothing waits: all of it is
// done from the window's main loop.
//
// THE LAYERS
//
// TLS is GLib's, and needs the package glib-networking; without it the state says
// so. The server's certificate is checked against its name.
//
// The WebSocket (RFC 6455) begins as an HTTP request, answered by 101 and a hash
// of the key that was sent. After it both ends send frames: a byte of flags and
// kind, a length, and the text. Ours are masked, as a client's have to be. A
// message may come in several frames, with a ping between them.
//
// In each message the first character is Engine.IO's: 0 opens, with the times of
// its pings; 2 is a ping, answered by 3; 1 closes; 4 is a message of Socket.IO's,
// whose own first character comes next: 0 connects, with who we are, 1
// disconnects, 2 is an event, 4 is a refusal, with the reason. So
//
//     <- 0{"sid":"...","pingInterval":5000,"pingTimeout":5000,...}
//     -> 40{"role":"report_wo","callsign":"W1AW",...}
//     <- 40{"sid":"..."}
//     <- 42["connection_successful"]
//     -> 42["freq_change",{"freq":14236000,"sideband":"USB"}]
//
// The link is ON at connection_successful, and events are sent only then. The
// server's own events are handed on as they come, some of them before it: the
// list of who is there is.
//
// WHEN IT IS LOST
//
// It is made again after 5 seconds, then 10, and so on doubling to five minutes,
// and after 5 again when a link has lasted a minute. The server pings every few
// seconds; a link on which nothing has come for the time it named, and 5 seconds
// more, is lost.
//
// A refusal is for the callsign or the grid, and would be the same again: it is
// not tried again until reporter_link_start() is called.
//
// None of what comes is trusted. A message longer than MESSAGE_MOST ends the link,
// and of a refusal only what prints is shown.
//
// The server is a name, or a name and a port. One that begins "http://" is
// spoken to without TLS, which is for the tests, on this same computer.
//
// reporter_link_hurry() is for the test: every wait is that many times shorter.

#include <gio/gio.h>
#include <string.h>

#include "reporter_link.h"

#define PLAIN "http://"
#define PLAIN_PORT 80
#define TLS_PORT 443
#define PATH "/socket.io/?EIO=4&transport=websocket"
#define WEBSOCKET_GUID "258EAFA5-E914-47DA-95CA-C5AB0DC85B11"
#define HTTP_END "\r\n\r\n"
#define SWITCHING "HTTP/1.1 101"
#define CONNECT_TAKES_S 20
#define GREETED_WITHIN_MS 20000
#define FIRST_WAIT_MS 5000
#define LONGEST_WAIT_MS 300000
#define LASTED_MS 60000
#define USUAL_SILENCE_MS 45000
#define LONGEST_SILENCE_MS 120000
#define SILENCE_SPARE_MS 5000
#define MS_PER_S 1000
#define US_PER_MS 1000
#define READ_AT_MOST 4096
#define HTTP_MOST 8192
#define MESSAGE_MOST (1024 * 1024)
#define UNSENT_MOST 65536
#define SERVER_ROOM 128
#define SAID_ROOM 300
#define KEY_BYTES 16
#define SHA1_BYTES 20
#define MASK_BYTES 4

// a frame's
#define LAST_PIECE 0x80
#define KIND 0x0f
#define MASKED 0x80
#define LENGTH 0x7f
#define LENGTH_IN_2 126
#define LENGTH_IN_8 127
#define KIND_MORE 0
#define KIND_TEXT 1
#define KIND_CLOSE 8
#define KIND_PING 9
#define KIND_PONG 10

static enum reporter_link_state state = REPORTER_LINK_OFF;
static reporter_link_fn state_taker;
static reporter_event_fn event_taker;
static char server[SERVER_ROOM];
static int is_plain;
static char *who;
static int times_faster = 1;

// each connection has a number, by which what comes late from one that is
// over is known and let go
static unsigned run;
static GCancellable *cancellable;
static GSocketConnection *connection;
static guint step_timer;
static guint silence_timer;
static int silence_ms;
static int wait_ms;
static gint64 on_since_us;

static char *accept_wanted;
static int is_upgraded;
static GByteArray *come;
static GByteArray *message;
static GByteArray *unsent;
static int is_writing;

static void connect_now(void);
static void read_more(void);
static void write_more(void);

static void say(enum reporter_link_state now, const char *said) {
	state = now;
	if (state_taker != NULL)
		state_taker(now, said);
}

static guint after(int ms, GSourceFunc call) {
	return g_timeout_add((guint)(ms / times_faster), call, NULL);
}

static void stop_timer(guint *timer) {
	if (*timer != 0)
		g_source_remove(*timer);
	*timer = 0;
}

static void let_go(void) {
	run++;
	stop_timer(&step_timer);
	stop_timer(&silence_timer);
	if (cancellable != NULL)
		g_cancellable_cancel(cancellable);
	g_clear_object(&cancellable);
	g_clear_object(&connection);
	g_clear_pointer(&come, g_byte_array_unref);
	g_clear_pointer(&message, g_byte_array_unref);
	g_clear_pointer(&unsent, g_byte_array_unref);
	g_clear_pointer(&accept_wanted, g_free);
	is_upgraded = 0;
	is_writing = 0;
}

/* lost, and made again */

static gboolean on_time_to_connect(gpointer unused) {
	(void)unused;
	step_timer = 0;
	connect_now();
	return G_SOURCE_REMOVE;
}

static void lose(const char *why) {
	char said[SAID_ROOM];
	int has_lasted = state == REPORTER_LINK_ON
		&& g_get_monotonic_time() - on_since_us
			>= (gint64)LASTED_MS / times_faster * US_PER_MS;

	let_go();
	if (wait_ms == 0 || has_lasted)
		wait_ms = FIRST_WAIT_MS;
	else
		wait_ms = MIN(wait_ms * 2, LONGEST_WAIT_MS);
	step_timer = after(wait_ms, on_time_to_connect);
	g_snprintf(said, sizeof(said), "%s; again in %d s", why, wait_ms / MS_PER_S);
	say(REPORTER_LINK_WAITING, said);
}

static gboolean on_not_greeted(gpointer unused) {
	(void)unused;
	step_timer = 0;
	lose("the server does not answer");
	return G_SOURCE_REMOVE;
}

static gboolean on_silence(gpointer unused) {
	(void)unused;
	silence_timer = 0;
	lose("nothing comes from the server");
	return G_SOURCE_REMOVE;
}

/* sending */

static void on_written(GObject *source, GAsyncResult *result, gpointer its_run) {
	GError *error = NULL;
	gssize count = g_output_stream_write_bytes_finish(G_OUTPUT_STREAM(source), result, &error);
	char why[SAID_ROOM];

	if (GPOINTER_TO_UINT(its_run) != run) {
		g_clear_error(&error);
		return;
	}
	is_writing = 0;
	if (count < 0) {
		g_snprintf(why, sizeof(why), "%s", error->message);
		g_error_free(error);
		lose(why);
		return;
	}
	g_byte_array_remove_range(unsent, 0, (guint)count);
	write_more();
}

static void write_more(void) {
	GBytes *bytes;

	if (is_writing || unsent->len == 0)
		return;
	is_writing = 1;
	bytes = g_bytes_new(unsent->data, unsent->len);
	g_output_stream_write_bytes_async(g_io_stream_get_output_stream(G_IO_STREAM(connection)),
		bytes, G_PRIORITY_DEFAULT, cancellable, on_written, GUINT_TO_POINTER(run));
	g_bytes_unref(bytes);
}

static void send_frame(int kind, const guint8 *data, gsize length) {
	guint8 head[2 + 8 + MASK_BYTES];
	guint32 random = g_random_int();
	guint8 mask[MASK_BYTES];
	guint8 masked;
	int n = 0;
	gsize i;

	memcpy(mask, &random, sizeof(mask));
	head[n++] = (guint8)(LAST_PIECE | kind);
	if (length < LENGTH_IN_2) {
		head[n++] = (guint8)(MASKED | length);
	} else {
		// nothing here is longer than two bytes can say
		head[n++] = MASKED | LENGTH_IN_2;
		head[n++] = (guint8)(length >> 8);
		head[n++] = (guint8)length;
	}
	g_byte_array_append(unsent, head, (guint)n);
	g_byte_array_append(unsent, mask, sizeof(mask));
	for (i = 0; i < length; i++) {
		masked = data[i] ^ mask[i % MASK_BYTES];
		g_byte_array_append(unsent, &masked, 1);
	}
	write_more();
}

static void send_text(const char *text) {
	send_frame(KIND_TEXT, (const guint8 *)text, strlen(text));
}

int reporter_link_send(const char *event, const char *json) {
	char *text;

	if (state != REPORTER_LINK_ON)
		return 0;
	if (unsent->len > UNSENT_MOST) {
		lose("the server does not take what is sent");
		return 0;
	}
	text = g_strdup_printf("42[\"%s\",%s]", event, json);
	send_text(text);
	g_free(text);
	return 1;
}

/* what the messages say */

static int number_after(const char *text, const char *name, int otherwise) {
	const char *found = strstr(text, name);

	if (found == NULL)
		return otherwise;
	return (int)g_ascii_strtoll(found + strlen(name), NULL, 10);
}

static void take_opening(const char *text) {
	char *answer;
	int most = number_after(text, "\"pingInterval\":", 0)
		+ number_after(text, "\"pingTimeout\":", 0);

	silence_ms = USUAL_SILENCE_MS;
	if (most > 0 && most <= LONGEST_SILENCE_MS)
		silence_ms = most + SILENCE_SPARE_MS;
	answer = g_strdup_printf("40%s", who);
	send_text(answer);
	g_free(answer);
}

static void take_refusal(const char *text) {
	const char *reason = strstr(text, "\"message\":\"");
	char said[SAID_ROOM];
	int n;

	g_strlcpy(said, "refused by the server: ", sizeof(said));
	n = (int)strlen(said);
	if (reason != NULL) {
		reason += strlen("\"message\":\"");
		for (; *reason != 0 && *reason != '"' && n < SAID_ROOM - 1; reason++) {
			if (*reason >= ' ' && *reason <= '~')
				said[n++] = *reason;
		}
	}
	said[n] = 0;
	let_go();
	say(REPORTER_LINK_REFUSED, said);
}

static void take_message(const char *text) {
	if (text[0] == '0') {
		take_opening(text);
	} else if (text[0] == '1' || g_str_has_prefix(text, "41")) {
		lose("the server ended the link");
	} else if (text[0] == '2') {
		send_text("3");
	} else if (g_str_has_prefix(text, "44")) {
		take_refusal(text);
	} else if (g_str_has_prefix(text, "42[\"connection_successful\"")
			&& state == REPORTER_LINK_CONNECTING) {
		stop_timer(&step_timer);
		on_since_us = g_get_monotonic_time();
		say(REPORTER_LINK_ON, "");
	} else if (g_str_has_prefix(text, "42") && event_taker != NULL) {
		event_taker(text + strlen("42"));
	}
}

/* the frames */

static void take_frame(int flags, const guint8 *data, gsize length) {
	int kind = flags & KIND;
	char *text;

	if (kind == KIND_PING) {
		send_frame(KIND_PONG, data, length);
		return;
	}
	if (kind == KIND_CLOSE) {
		lose("the server ended the link");
		return;
	}
	if (kind != KIND_TEXT && kind != KIND_MORE)
		return;
	if (kind == KIND_TEXT)
		g_byte_array_set_size(message, 0);
	if (message->len + length > MESSAGE_MOST) {
		lose("the server sends too much");
		return;
	}
	g_byte_array_append(message, data, (guint)length);
	if (!(flags & LAST_PIECE))
		return;
	text = g_strndup((const char *)message->data, message->len);
	g_byte_array_set_size(message, 0);
	take_message(text);
	g_free(text);
}

// one frame of what has come, if it is all there
static int take_one_frame(void) {
	const guint8 *d = come->data;
	guint8 *frame;
	guint64 length;
	gsize head = 2;
	int flags;
	int i;

	if (come->len < head)
		return 0;
	flags = d[0];
	length = d[1] & LENGTH;
	if (length == LENGTH_IN_2)
		head += 2;
	if (length == LENGTH_IN_8)
		head += 8;
	if (come->len < head)
		return 0;
	if (head > 2) {
		length = 0;
		for (i = 2; i < (int)head; i++)
			length = length << 8 | d[i];
	}
	// a server does not mask, and a ping is short
	if ((d[1] & MASKED) || length > MESSAGE_MOST
			|| ((flags & KIND) >= KIND_CLOSE && length >= LENGTH_IN_2)) {
		lose("the server sends what is not understood");
		return 0;
	}
	if (come->len < head + length)
		return 0;
	// g_memdup2() is not in the GLib of a zbitx's Raspbian buster
	frame = g_malloc(length);
	if (length > 0)
		memcpy(frame, d + head, length);
	g_byte_array_remove_range(come, 0, (guint)(head + length));
	take_frame(flags, frame, length);
	g_free(frame);
	return 1;
}

/* the beginning, in HTTP */

static char *hash_of(const char *key) {
	GChecksum *sum = g_checksum_new(G_CHECKSUM_SHA1);
	guint8 digest[SHA1_BYTES];
	gsize length = sizeof(digest);

	g_checksum_update(sum, (const guchar *)key, -1);
	g_checksum_update(sum, (const guchar *)WEBSOCKET_GUID, -1);
	g_checksum_get_digest(sum, digest, &length);
	g_checksum_free(sum);
	return g_base64_encode(digest, length);
}

static void ask_for_websocket(void) {
	guint8 bytes[KEY_BYTES];
	char *key;
	char *request;
	int i;

	for (i = 0; i < KEY_BYTES; i++)
		bytes[i] = (guint8)g_random_int_range(0, 256);
	key = g_base64_encode(bytes, sizeof(bytes));
	accept_wanted = hash_of(key);
	request = g_strdup_printf("GET " PATH " HTTP/1.1\r\n"
		"Host: %s\r\n"
		"Upgrade: websocket\r\n"
		"Connection: Upgrade\r\n"
		"Sec-WebSocket-Key: %s\r\n"
		"Sec-WebSocket-Version: 13\r\n"
		"User-Agent: zbitxre" HTTP_END, server, key);
	g_byte_array_append(unsent, (const guint8 *)request, (guint)strlen(request));
	g_free(request);
	g_free(key);
	write_more();
}

static int is_accepted(char **lines) {
	int i;

	if (!g_str_has_prefix(lines[0], SWITCHING))
		return 0;
	for (i = 1; lines[i] != NULL; i++) {
		if (!g_ascii_strncasecmp(lines[i], "Sec-WebSocket-Accept:",
				strlen("Sec-WebSocket-Accept:")))
			return !strcmp(g_strstrip(lines[i] + strlen("Sec-WebSocket-Accept:")),
				accept_wanted);
	}
	return 0;
}

static void take_http(void) {
	char why[SAID_ROOM];
	char *text = g_strndup((const char *)come->data, come->len);
	char *end = strstr(text, HTTP_END);
	char **lines;

	if (end == NULL) {
		g_free(text);
		if (come->len > HTTP_MOST)
			lose("the server does not answer as FreeDV Reporter does");
		return;
	}
	*end = 0;
	lines = g_strsplit(text, "\r\n", -1);
	is_upgraded = is_accepted(lines);
	if (is_upgraded) {
		g_byte_array_remove_range(come, 0, (guint)(end - text + strlen(HTTP_END)));
	} else {
		g_strcanon(lines[0], "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz"
			"0123456789/. ", ' ');
		g_snprintf(why, sizeof(why), "the server answers %.60s", lines[0]);
		lose(why);
	}
	g_strfreev(lines);
	g_free(text);
}

/* reading */

static void on_read(GObject *source, GAsyncResult *result, gpointer its_run) {
	GError *error = NULL;
	GBytes *bytes = g_input_stream_read_bytes_finish(G_INPUT_STREAM(source), result, &error);
	char why[SAID_ROOM];
	const guint8 *data;
	unsigned this_run = GPOINTER_TO_UINT(its_run);
	gsize count = 0;

	if (this_run != run) {
		g_clear_error(&error);
		g_clear_pointer(&bytes, g_bytes_unref);
		return;
	}
	if (bytes == NULL) {
		g_snprintf(why, sizeof(why), "%s", error->message);
		g_error_free(error);
		lose(why);
		return;
	}
	data = g_bytes_get_data(bytes, &count);
	if (count > 0)
		g_byte_array_append(come, data, (guint)count);
	g_bytes_unref(bytes);
	if (count == 0) {
		lose("the server ended the link");
		return;
	}
	stop_timer(&silence_timer);
	silence_timer = after(silence_ms, on_silence);
	if (!is_upgraded)
		take_http();
	// whoever is told of the state may stop the link
	while (run == this_run && is_upgraded && take_one_frame())
		;
	if (run == this_run)
		read_more();
}

static void read_more(void) {
	g_input_stream_read_bytes_async(g_io_stream_get_input_stream(G_IO_STREAM(connection)),
		READ_AT_MOST, G_PRIORITY_DEFAULT, cancellable, on_read, GUINT_TO_POINTER(run));
}

/* connecting */

static void on_connected(GObject *source, GAsyncResult *result, gpointer its_run) {
	GError *error = NULL;
	GSocketConnection *made =
		g_socket_client_connect_to_host_finish(G_SOCKET_CLIENT(source), result, &error);
	char why[SAID_ROOM];

	if (GPOINTER_TO_UINT(its_run) != run) {
		g_clear_error(&error);
		g_clear_object(&made);
		return;
	}
	if (made == NULL) {
		g_snprintf(why, sizeof(why), "%s", error->message);
		g_error_free(error);
		lose(why);
		return;
	}
	connection = made;
	// the time allowed was for connecting; the pings are watched after it
	g_socket_set_timeout(g_socket_connection_get_socket(connection), 0);
	come = g_byte_array_new();
	message = g_byte_array_new();
	unsent = g_byte_array_new();
	silence_ms = USUAL_SILENCE_MS;
	step_timer = after(GREETED_WITHIN_MS, on_not_greeted);
	ask_for_websocket();
	read_more();
}

static void connect_now(void) {
	GSocketClient *client;
	int port = TLS_PORT;

	if (is_plain)
		port = PLAIN_PORT;
	if (!is_plain && !g_tls_backend_supports_tls(g_tls_backend_get_default())) {
		say(REPORTER_LINK_REFUSED, "the radio's computer needs the package glib-networking");
		return;
	}
	cancellable = g_cancellable_new();
	client = g_socket_client_new();
	g_socket_client_set_timeout(client, CONNECT_TAKES_S);
	g_socket_client_set_enable_proxy(client, FALSE);
	g_socket_client_set_tls(client, !is_plain);
	g_socket_client_connect_to_host_async(client, server, (guint16)port, cancellable,
		on_connected, GUINT_TO_POINTER(run));
	g_object_unref(client);
	say(REPORTER_LINK_CONNECTING, "connecting");
}

// who is the JSON that says who we are
void reporter_link_start(const char *new_server, const char *new_who, reporter_link_fn take_state,
		reporter_event_fn take_event) {
	let_go();
	state_taker = take_state;
	event_taker = take_event;
	is_plain = g_str_has_prefix(new_server, PLAIN);
	if (is_plain)
		new_server += strlen(PLAIN);
	g_strlcpy(server, new_server, sizeof(server));
	g_free(who);
	who = g_strdup(new_who);
	wait_ms = 0;
	connect_now();
}

void reporter_link_stop(void) {
	let_go();
	say(REPORTER_LINK_OFF, "");
}

enum reporter_link_state reporter_link_state(void) {
	return state;
}

void reporter_link_hurry(int times) {
	times_faster = times;
}
