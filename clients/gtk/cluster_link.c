// SPDX-License-Identifier: GPL-3.0-or-later
//
// cluster_link.c — the connection to a DX cluster: made, logged in on, read
// a line at a time, and made again when it is lost.
//
// Written on 25 December 2026 for KK4DAS's display of a cluster's spots.
// What the lines say is spots.c's.
//
// A cluster is a program one reaches by telnet. It greets, asks for a
// callsign, and from then on sends a line whenever anybody has spotted a
// station. The host is given as name:port, and without a port it is 7300.
//
// HOW IT IS SERVED
//
// There is no thread. It is GLib's sockets, as the window's connection to
// the radio is, and all of it, the looking up of the name as well, is done
// from the window's main loop, which waits for none of it.
//
// LOGGING IN
//
// The question has no line end after it, "login: " or "Please enter your
// call: ", so what has come of a line not yet ended is looked at for one. A
// cluster that asks in other words is given the callsign after
// ASKED_WITHIN_MS all the same. If it asks for a password there is none to
// give, and the link is ended and says so.
//
// After the callsign come the owner's own commands, such as SET/FT8, with
// ";" between them, a second apart. They are sent again at each login, so
// one that would send a spot or an announcement, to every cluster in the
// world, is not sent.
//
// Then it is asked for its last hundred spots, as KK4DAS wished on 26
// December 2026, so that there is something to see at once, and so that what
// was missed while a link was lost is made good. It is SH/DX/100 with a "/"
// because to CC Cluster SH/DX 100 is a band; AR-Cluster has the same form,
// and DXSpider takes it for its own. One that does not know it says so in a
// line that is no spot, and nothing is lost.
//
// Nothing else is ever sent by itself but an empty line, below. A spot of the
// owner's own goes by cluster_link_send(), when the owner sends it from
// spot_page.c, and at no other time: it is not kept for a later link.
//
// WHEN IT IS LOST
//
// It is made again after 30 seconds, then a minute, and so on doubling to
// five minutes. It goes back to 30 seconds only when a link has lasted five
// minutes: some clusters drop the first of two logins with a callsign, and
// two programs with the same one would otherwise throw each other out
// twice a minute, all day.
//
// A link can be gone with nothing said, when a router forgets it. After
// fifteen minutes of silence an empty line is sent, which a cluster answers
// with its prompt; if another minute is silent too, the link is lost.
//
// WHAT IS TAKEN OUT
//
// Telnet's own commands, which begin with the byte 255, are passed over and
// not answered. A line longer than CLUSTER_LINE_ROOM is cut. Anything may
// come from the other end, and none of it is trusted.
//
// cluster_link_hurry() is for the test: every wait is that many times
// shorter.

#include <ctype.h>
#include <gio/gio.h>
#include <string.h>

#include "cluster_link.h"

#define USUAL_PORT 7300
#define CONNECT_TAKES_S 20
#define ASKED_WITHIN_MS 5000
#define SETTLED_AFTER_MS 3000
#define COMMAND_EVERY_MS 1000
#define FIRST_WAIT_MS 30000
#define LONGEST_WAIT_MS 300000
#define LASTED_MS 300000
#define SILENCE_LOOKED_AT_MS 60000
#define SILENT_LOOKS 15
#define MS_PER_S 1000
#define US_PER_MS 1000
#define READ_AT_MOST 4096
#define SAID_ROOM 400
#define LINE_END "\r\n"
#define SPOT_BEGINS "DX de "
#define LAST_SPOTS "SH/DX/100"

// telnet's commands
#define IAC 255
#define DONT 254
#define WILL 251
#define SUBNEGOTIATION 250
#define SUBNEGOTIATION_END 240

enum telnet { IN_TEXT, AFTER_IAC, AT_OPTION, IN_SUBNEGOTIATION, IAC_IN_SUBNEGOTIATION };

static enum cluster_state state = CLUSTER_OFF;
static cluster_line_fn line_taker;
static cluster_state_fn state_taker;
static char host[CLUSTER_HOST_ROOM];
static char callsign[CLUSTER_CALLSIGN_ROOM];
static char commands[CLUSTER_COMMANDS_ROOM];
static int times_faster = 1;

// each connection has a number, by which what comes late from one that is
// over is known and let go
static unsigned run;
static GCancellable *cancellable;
static GSocketConnection *connection;
static guint step_timer;
static guint silence_timer;
static int silent_looks;
static int wait_ms;
static gint64 on_since_us;
static const char *next_command;
static int is_list_asked;

static char line[CLUSTER_LINE_ROOM];
static int line_length;
static char last_line[CLUSTER_LINE_ROOM];
static enum telnet telnet;

static void connect_now(void);
static void read_more(void);

static void say(enum cluster_state now, const char *said) {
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
	line_length = 0;
	telnet = IN_TEXT;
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
	int has_lasted = state == CLUSTER_ON
		&& g_get_monotonic_time() - on_since_us
			>= (gint64)LASTED_MS / times_faster * US_PER_MS;

	let_go();
	if (wait_ms == 0 || has_lasted)
		wait_ms = FIRST_WAIT_MS;
	else
		wait_ms = MIN(wait_ms * 2, LONGEST_WAIT_MS);
	step_timer = after(wait_ms, on_time_to_connect);
	g_snprintf(said, sizeof(said), "%s; again in %d s", why, wait_ms / MS_PER_S);
	say(CLUSTER_WAITING, said);
}

/* sending */

static int send_text(const char *text) {
	char sent[CLUSTER_COMMANDS_ROOM + sizeof(LINE_END)];
	int length = g_snprintf(sent, sizeof(sent), "%s" LINE_END, text);

	// a line this short goes whole or the link is of no use; it is never
	// waited for
	if (g_socket_send_with_blocking(g_socket_connection_get_socket(connection), sent,
			length, FALSE, NULL, NULL) == length)
		return 1;
	lose("the cluster does not take what is sent");
	return 0;
}

// one line, and only on a link that is logged in on
int cluster_link_send(const char *text) {
	if (state != CLUSTER_ON || text[0] == 0 || strpbrk(text, LINE_END) != NULL)
		return 0;
	return send_text(text);
}

static int is_command_sent(const char *command) {
	return command[0] != 0 && g_ascii_strncasecmp(command, "dx", 2)
		&& g_ascii_strncasecmp(command, "an", 2);
}

static gboolean on_time_for_command(gpointer unused) {
	char command[CLUSTER_COMMANDS_ROOM];
	int length;

	(void)unused;
	step_timer = 0;
	while (*next_command != 0) {
		length = (int)strcspn(next_command, ";");
		g_snprintf(command, sizeof(command), "%.*s", length, next_command);
		next_command += length;
		if (*next_command == ';')
			next_command++;
		g_strstrip(command);
		if (!is_command_sent(command))
			continue;
		if (send_text(command))
			step_timer = after(COMMAND_EVERY_MS, on_time_for_command);
		return G_SOURCE_REMOVE;
	}
	if (!is_list_asked) {
		is_list_asked = 1;
		send_text(LAST_SPOTS);
	}
	return G_SOURCE_REMOVE;
}

/* logging in */

static gboolean on_settled(gpointer unused) {
	unsigned this_run = run;

	(void)unused;
	step_timer = 0;
	on_since_us = g_get_monotonic_time();
	next_command = commands;
	is_list_asked = 0;
	say(CLUSTER_ON, host);
	if (run == this_run)
		on_time_for_command(NULL);
	return G_SOURCE_REMOVE;
}

static void log_in(void) {
	stop_timer(&step_timer);
	line_length = 0;
	if (!send_text(callsign))
		return;
	step_timer = after(SETTLED_AFTER_MS, on_settled);
	say(CLUSTER_LOGGING_IN, "logging in");
}

static gboolean on_not_asked(gpointer unused) {
	(void)unused;
	step_timer = 0;
	log_in();
	return G_SOURCE_REMOVE;
}

static int is_question(const char *about) {
	char text[CLUSTER_LINE_ROOM];
	char *found;

	g_snprintf(text, sizeof(text), "%.*s", line_length, line);
	g_strchomp(text);
	if (!g_str_has_suffix(text, ":") && !g_str_has_suffix(text, ">")
			&& !g_str_has_suffix(text, "?"))
		return 0;
	found = g_ascii_strdown(text, -1);
	g_strlcpy(text, found, sizeof(text));
	g_free(found);
	return strstr(text, about) != NULL;
}

// what has come of a line that is not ended
static void look_for_question(void) {
	if (state == CLUSTER_CONNECTING && (is_question("login") || is_question("call"))) {
		log_in();
		return;
	}
	if (state == CLUSTER_LOGGING_IN && is_question("password")) {
		let_go();
		say(CLUSTER_OFF, "the cluster asks for a password, and there is none to give");
	}
}

/* reading */

static void end_line(void) {
	char ended[CLUSTER_LINE_ROOM];
	char *spot;
	char *before;

	memcpy(ended, line, line_length);
	ended[line_length] = 0;
	line_length = 0;
	g_strchomp(ended);
	if (ended[0] == 0)
		return;
	g_strlcpy(last_line, ended, sizeof(last_line));
	// a prompt has no line end, and the next spot then follows it
	spot = strstr(ended, SPOT_BEGINS);
	if (spot != NULL) {
		before = spot;
		while (before > ended && before[-1] == ' ')
			before--;
		if (before > ended && before[-1] == '>') {
			line_taker(spot);
			return;
		}
	}
	line_taker(ended);
}

static void take_text(unsigned char c) {
	if (c == '\n' || c == '\r') {
		end_line();
		return;
	}
	if (c == '\t')
		c = ' ';
	if (c >= ' ' && line_length < CLUSTER_LINE_ROOM - 1)
		line[line_length++] = (char)c;
}

static void take_byte(unsigned char c) {
	switch (telnet) {
	case IN_TEXT:
		if (c == IAC)
			telnet = AFTER_IAC;
		else
			take_text(c);
		break;
	case AFTER_IAC:
		telnet = IN_TEXT;
		if (c >= WILL && c <= DONT)
			telnet = AT_OPTION;
		if (c == SUBNEGOTIATION)
			telnet = IN_SUBNEGOTIATION;
		break;
	case AT_OPTION:
		telnet = IN_TEXT;
		break;
	case IN_SUBNEGOTIATION:
		if (c == IAC)
			telnet = IAC_IN_SUBNEGOTIATION;
		break;
	case IAC_IN_SUBNEGOTIATION:
		telnet = IN_SUBNEGOTIATION;
		if (c == SUBNEGOTIATION_END)
			telnet = IN_TEXT;
		break;
	}
}

static void on_read(GObject *source, GAsyncResult *result, gpointer its_run) {
	GError *error = NULL;
	GBytes *bytes = g_input_stream_read_bytes_finish(G_INPUT_STREAM(source), result, &error);
	char why[SAID_ROOM];
	const unsigned char *data;
	unsigned this_run = GPOINTER_TO_UINT(its_run);
	gsize count = 0;
	gsize i;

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
	silent_looks = 0;
	// whoever takes a line may stop the link
	for (i = 0; i < count && run == this_run; i++)
		take_byte(data[i]);
	g_bytes_unref(bytes);
	if (run != this_run)
		return;
	if (count == 0) {
		end_line();
		if (run != this_run)
			return;
		g_strlcpy(why, "the cluster ended the link", sizeof(why));
		if (last_line[0] != 0)
			g_snprintf(why, sizeof(why), "the cluster ended the link: %s", last_line);
		lose(why);
		return;
	}
	look_for_question();
	if (connection != NULL)
		read_more();
}

static void read_more(void) {
	g_input_stream_read_bytes_async(g_io_stream_get_input_stream(G_IO_STREAM(connection)),
		READ_AT_MOST, G_PRIORITY_DEFAULT, cancellable, on_read, GUINT_TO_POINTER(run));
}

static gboolean on_look_at_silence(gpointer unused) {
	(void)unused;
	silent_looks++;
	if (silent_looks == SILENT_LOOKS)
		return send_text("");
	if (silent_looks > SILENT_LOOKS) {
		lose("nothing comes from the cluster");
		return G_SOURCE_REMOVE;
	}
	return G_SOURCE_CONTINUE;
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
	// the time allowed was for connecting; a quiet cluster is not a fault
	g_socket_set_timeout(g_socket_connection_get_socket(connection), 0);
	silent_looks = 0;
	silence_timer = after(SILENCE_LOOKED_AT_MS, on_look_at_silence);
	step_timer = after(ASKED_WITHIN_MS, on_not_asked);
	read_more();
}

static void connect_now(void) {
	GSocketClient *client;
	char said[SAID_ROOM];

	last_line[0] = 0;
	cancellable = g_cancellable_new();
	client = g_socket_client_new();
	g_socket_client_set_timeout(client, CONNECT_TAKES_S);
	g_socket_client_set_enable_proxy(client, FALSE);
	g_socket_client_connect_to_host_async(client, host, USUAL_PORT, cancellable,
		on_connected, GUINT_TO_POINTER(run));
	g_object_unref(client);
	g_snprintf(said, sizeof(said), "connecting to %s", host);
	say(CLUSTER_CONNECTING, said);
}

static int is_callsign(const char *text) {
	int has_letter = 0;
	int has_digit = 0;

	if (strlen(text) >= CLUSTER_CALLSIGN_ROOM)
		return 0;
	for (; *text != 0; text++) {
		if (g_ascii_isalpha(*text))
			has_letter = 1;
		else if (g_ascii_isdigit(*text))
			has_digit = 1;
		else if (*text != '/' && *text != '-')
			return 0;
	}
	return has_letter && has_digit;
}

static void copy_what_prints(char *to, int room, const char *from) {
	int n = 0;

	for (; *from != 0 && n < room - 1; from++) {
		if (*from >= ' ' && *from <= '~')
			to[n++] = *from;
	}
	to[n] = 0;
}

int cluster_link_start(const char *new_host, const char *new_callsign, const char *new_commands,
		cluster_line_fn take_line, cluster_state_fn take_state) {
	let_go();
	line_taker = take_line;
	state_taker = take_state;
	if (!is_callsign(new_callsign)) {
		say(CLUSTER_OFF, "a cluster needs your callsign: set MYCALLSIGN");
		return -1;
	}
	if (new_host[0] == 0 || strlen(new_host) >= CLUSTER_HOST_ROOM) {
		say(CLUSTER_OFF, "no cluster is chosen");
		return -1;
	}
	g_strlcpy(host, new_host, sizeof(host));
	g_strlcpy(callsign, new_callsign, sizeof(callsign));
	copy_what_prints(commands, sizeof(commands), new_commands);
	wait_ms = 0;
	connect_now();
	return 0;
}

void cluster_link_stop(void) {
	let_go();
	say(CLUSTER_OFF, "");
}

enum cluster_state cluster_link_state(void) {
	return state;
}

void cluster_link_hurry(int times) {
	times_faster = times;
}
