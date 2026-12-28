// SPDX-License-Identifier: GPL-3.0-or-later
//
// test_reporter.c — clients/gtk/reporter.c and reporter_link.c, the station on
// FreeDV Reporter, against a pretend server in this same program, on a port of
// the loopback address that the system picks: when the station is on the list,
// what is reported, a message in pieces, a refusal, a link that is lost, one that
// goes silent, and a server that is something else.
//
// qso.freedv.org is never reached, and the callsigns are made up.

#include <gio/gio.h>
#include <glib/gstdio.h>
#include <stdio.h>
#include <string.h>

#include "freedv_stations.h"
#include "reporter.h"
#include "reporter_link.h"

#define GIVEN_UP_AFTER_US (10 * G_USEC_PER_SEC)
#define TEXT_ROOM 16384
#define A_MOMENT_US 500000
#define HURRY 20
#define HURRY_SILENCE 100
#define GUID "258EAFA5-E914-47DA-95CA-C5AB0DC85B11"
#define WELCOME "42[\"connection_successful\"]"
#define OPENING "0{\"sid\":\"x\",\"upgrades\":[],\"pingInterval\":5000,\"pingTimeout\":5000}"

static int checks_failed;
static GSocketService *service;
static char *settings;
static char address[64];

// the pretend server's end
static GSocketConnection *caller;
static GByteArray *come;
static int is_upgraded;
static int calls;
static int is_gone;
static int unmasked;
static char http_answer[TEXT_ROOM];
static char heard[TEXT_ROOM];
static int changes;
static char asked[256];

static void expect(int ok, const char *what) {
	if (ok) {
		printf("  ok      %s\n", what);
		return;
	}
	printf("  FAILED  %s\n          heard \"%s\"\n          status \"%s\"\n", what, heard,
		reporter_status());
	checks_failed++;
}

static void note_change(void) {
	changes++;
}

static void note_asked(const char *text) {
	g_strlcpy(asked, text, sizeof(asked));
}

static int others(void) {
	return freedv_stations_list(NULL, 0, 0, "");
}

static void send_bytes(const void *bytes, gsize count) {
	g_socket_send(g_socket_connection_get_socket(caller), bytes, count, NULL, NULL);
}

static void send_frame(int flags, const char *text) {
	guint8 frame[TEXT_ROOM];
	gsize length = strlen(text);
	gsize n = 2;

	frame[0] = (guint8)flags;
	frame[1] = (guint8)length;
	if (length > 125) {
		frame[1] = 126;
		frame[2] = (guint8)(length >> 8);
		frame[3] = (guint8)length;
		n = 4;
	}
	memcpy(frame + n, text, length);
	send_bytes(frame, n + length);
}

static void send(const char *text) {
	send_frame(0x81, text);
}

static gboolean on_call(GSocketService *from, GSocketConnection *made, GObject *source,
		gpointer unused) {
	(void)from;
	(void)source;
	(void)unused;
	g_set_object(&caller, made);
	g_socket_set_blocking(g_socket_connection_get_socket(caller), FALSE);
	g_byte_array_set_size(come, 0);
	is_upgraded = 0;
	is_gone = 0;
	calls++;
	return TRUE;
}

static void answer_http(void) {
	char *text = g_strndup((char *)come->data, come->len);
	char *key = strstr(text, "Sec-WebSocket-Key: ");
	GChecksum *sum = g_checksum_new(G_CHECKSUM_SHA1);
	guint8 digest[20];
	gsize length = sizeof(digest);
	char *hash;
	char *answer;

	if (strstr(text, "\r\n\r\n") != NULL && key != NULL) {
		g_strlcat(heard, strtok(text, "\r"), sizeof(heard));
		key += strlen("Sec-WebSocket-Key: ");
		key[strcspn(key, "\r")] = 0;
		g_checksum_update(sum, (guint8 *)key, -1);
		g_checksum_update(sum, (const guint8 *)GUID, -1);
		g_checksum_get_digest(sum, digest, &length);
		hash = g_base64_encode(digest, length);
		answer = g_strdup_printf("HTTP/1.1 101 Switching Protocols\r\nupgrade: websocket\r\n"
			"sec-websocket-accept: %s\r\n\r\n", hash);
		if (http_answer[0] != 0)
			send_bytes(http_answer, strlen(http_answer));
		else
			send_bytes(answer, strlen(answer));
		is_upgraded = 1;
		g_byte_array_set_size(come, 0);
		g_free(answer);
		g_free(hash);
		if (http_answer[0] == 0)
			send(OPENING);
	}
	g_checksum_free(sum);
	g_free(text);
}

static int take_frame(void) {
	guint8 *d;
	gsize length;
	gsize head = 2;
	gsize i;
	char text[TEXT_ROOM];

	if (come->len < 2)
		return 0;
	d = come->data;
	length = d[1] & 0x7f;
	if (length == 126) {
		if (come->len < 4)
			return 0;
		length = (gsize)(d[2] << 8 | d[3]);
		head = 4;
	}
	if (come->len < head + 4 + length)
		return 0;
	if (!(d[1] & 0x80))
		unmasked++;
	for (i = 0; i < length; i++)
		text[i] = (char)(d[head + 4 + i] ^ d[head + i % 4]);
	text[length] = 0;
	if ((d[0] & 0x0f) == 10)
		g_strlcat(heard, "|pong ", sizeof(heard));
	else
		g_strlcat(heard, "|", sizeof(heard));
	g_strlcat(heard, text, sizeof(heard));
	g_byte_array_remove_range(come, 0, (guint)(head + 4 + length));
	return 1;
}

static void listen_to_caller(void) {
	guint8 bytes[TEXT_ROOM];
	gssize count;

	if (caller == NULL)
		return;
	count = g_socket_receive(g_socket_connection_get_socket(caller), (char *)bytes,
		sizeof(bytes), NULL, NULL);
	if (count == 0)
		is_gone = 1;
	if (count <= 0)
		return;
	g_byte_array_append(come, bytes, (guint)count);
	if (!is_upgraded)
		answer_http();
	while (is_upgraded && take_frame())
		;
}

static gboolean wake(gpointer unused) {
	(void)unused;
	return G_SOURCE_CONTINUE;
}

static void turn(void) {
	g_main_context_iteration(NULL, TRUE);
	listen_to_caller();
}

static void pass(gint64 us) {
	gint64 end = g_get_monotonic_time() + us;

	while (g_get_monotonic_time() < end)
		turn();
}

static int comes(const char *wanted) {
	gint64 end = g_get_monotonic_time() + GIVEN_UP_AFTER_US;

	while (strstr(heard, wanted) == NULL && g_get_monotonic_time() < end)
		turn();
	return strstr(heard, wanted) != NULL;
}

static int says(const char *wanted) {
	gint64 end = g_get_monotonic_time() + GIVEN_UP_AFTER_US;

	while (strstr(reporter_status(), wanted) == NULL && g_get_monotonic_time() < end)
		turn();
	return strstr(reporter_status(), wanted) != NULL;
}

static int goes(void) {
	gint64 end = g_get_monotonic_time() + GIVEN_UP_AFTER_US;

	while (!is_gone && g_get_monotonic_time() < end)
		turn();
	return is_gone;
}

static int is_called(int times) {
	gint64 end = g_get_monotonic_time() + GIVEN_UP_AFTER_US;

	while (calls < times && g_get_monotonic_time() < end)
		turn();
	return calls >= times;
}

static void welcome(void) {
	comes("|40{");
	send("40{\"sid\":\"y\"}");
	send(WELCOME);
	says("ON THE LIST");
}

static void test_when(void) {
	printf(" when the station is on the list\n");
	expect(!reporter_is_on() && !strcmp(reporter_status(), "OFF"), "it is OFF with no file");
	reporter_took("MYCALLSIGN", "N0CALL");
	reporter_took("MYGRID", "FN31PR");
	reporter_tuned(14236000);
	reporter_took("MODE", "RADE2");
	pass(A_MOMENT_US);
	expect(calls == 0, "and nothing is connected to while it is");
	reporter_took("MODE", "USB");
	expect(reporter_switch() && reporter_is_on(), "it is switched ON, and that is kept");
	pass(A_MOMENT_US);
	expect(calls == 0 && says("waits for RADE1 or RADE2"), "in USB it waits");
	reporter_took("MODE", "RADE1");
	reporter_took("MODE", "RADE2");
	reporter_took("MODE", "VOIP");
	pass(A_MOMENT_US);
	expect(calls == 0, "a knob turned past the two modes does not connect");
	reporter_took("MYCALLSIGN", "");
	reporter_took("MODE", "RADE2");
	pass(A_MOMENT_US);
	expect(calls == 0 && says("needs MYCALLSIGN"), "nor does a radio with no callsign");
	reporter_took("MYCALLSIGN", "N0CALL");
	expect(is_called(1), "in RADE2, with one, it does");
}

static void test_reports(void) {
	printf(" what is reported\n");
	expect(comes("GET /socket.io/?EIO=4&transport=websocket HTTP/1.1"), "it asks for a WebSocket");
	expect(comes("|40{\"role\":\"report\",\"callsign\":\"N0CALL\",\"grid_square\":\"FN31PR\","
		"\"version\":\"zbitxre\",\"rx_only\":false,\"os\":\"linux\",\"protocol_version\":2}"),
		"it says who it is");
	send("40{\"sid\":\"y\"}");
	pass(A_MOMENT_US);
	expect(strstr(heard, "|42") == NULL, "nothing is reported before the server is ready");
	// the list comes before the server says it is ready
	send("42[\"bulk_update\",[[\"new_connection\",{\"sid\":\"a\",\"callsign\":\"W1AW\"}],"
		"[\"freq_change\",{\"sid\":\"a\",\"freq\":7174000}]]]");
	// a message in two pieces, with a ping between them
	send_frame(0x01, "42[\"connection_");
	send_frame(0x89, "hello");
	send_frame(0x80, "successful\"]");
	expect(says("ON THE LIST as N0CALL, FN31PR"), "the status says so when it is on the list");
	expect(others() == 1 && reporter_is_listed(), "and who else is on it is known");
	send("42[\"qsy_request\",{\"callsign\":\"W1AW\",\"frequency\":7194000,\"message\":\"\"}]");
	expect(comes("|pong hello"), "a ping of the WebSocket's is answered");
	expect(comes("|42[\"freq_change\",{\"freq\":14236000,\"sideband\":\"USB\"}]"),
		"the frequency and the sideband");
	expect(comes("|42[\"tx_report\",{\"mode\":\"RADEV2\",\"transmitting\":false}]"),
		"the mode, and that it is not transmitting");
	send("2");
	expect(comes("|3"), "a ping of the server's is answered");
	pass(A_MOMENT_US);
	expect(strstr(heard, "rx_report") == NULL, "nobody is reported while nothing is held");
	reporter_took("RADE_STATUS", "SYNC -3 dB +0 Hz");
	expect(comes("|42[\"rx_report\",{\"callsign\":\"\",\"mode\":\"RADEV2\",\"snr\":-3}]"),
		"a signal whose callsign is not known yet");
	reporter_took("RADE_HEARD", "W9ZZZ");
	pass(A_MOMENT_US);
	expect(strstr(heard, "W9ZZZ") == NULL, "a callsign kept through a fade is not reported");
	reporter_took("RADE_HEARD_NOW", "W1AW/4");
	expect(comes("|42[\"rx_report\",{\"callsign\":\"W1AW/4\",\"mode\":\"RADEV2\",\"snr\":-3}]"),
		"and one that is read now is");
	heard[0] = 0;
	reporter_took("TX", "ON");
	expect(comes("|42[\"tx_report\",{\"mode\":\"RADEV2\",\"transmitting\":true}]"),
		"that it transmits");
	pass(A_MOMENT_US);
	expect(strstr(heard, "rx_report") == NULL, "nobody is heard while it does");
	reporter_took("RADE_STATUS", "--");
	reporter_took("TX", "OFF");
	expect(comes("\"transmitting\":false}]"), "and that it has stopped");
	heard[0] = 0;
	reporter_tuned(7177000);
	reporter_tuned(7177500);
	reporter_tuned(7178000);
	expect(comes("|42[\"freq_change\",{\"freq\":7178000,\"sideband\":\"USB\"}]")
		&& strstr(heard, "7177") == NULL, "a frequency, when the dial has come to rest");
	reporter_took("MODE", "RADE1");
	expect(comes("|42[\"tx_report\",{\"mode\":\"RADEV1\",\"transmitting\":false}]")
		&& comes("{\"freq\":7178000,\"sideband\":\"LSB\"}]") && calls == 1,
		"RADE1, on the same link, and its sideband at 7 MHz");
	expect(unmasked == 0, "and every frame was masked");
}

static void test_leaving(void) {
	printf(" off the list\n");
	expect(!strcmp(asked, "W1AW asks you to come to 7.1940 MHz"), "being asked to move is said");
	reporter_took("MODE", "USB");
	expect(others() == 0 && !reporter_is_listed(), "the others are forgotten on leaving RADE");
	expect(goes() && says("waits for"), "on leaving RADE the link is ended");
	calls = 0;
	heard[0] = 0;
	reporter_took("MODE", "RADE2");
	expect(is_called(1) && comes("|40{"), "and made again on coming back");
	welcome();
	reporter_radio_lost();
	expect(goes(), "it is ended when the radio is lost");
	calls = 0;
	reporter_took("MODE", "RADE2");
	pass(A_MOMENT_US);
	expect(calls == 0, "and not made until the frequency is known again");
	heard[0] = 0;
	reporter_tuned(14236000);
	expect(is_called(1) && comes("|40{"), "which it then is");
	welcome();
	calls = 0;
	heard[0] = 0;
	reporter_took("MYGRID", "FN\"31\\");
	expect(is_called(1) && comes("\"grid_square\":\"FN31\""),
		"a new grid is given afresh, with nothing in it that is not a grid's");
	welcome();
}

static void test_trouble(void) {
	char *file;

	printf(" trouble\n");
	reporter_link_hurry(HURRY);
	calls = 0;
	heard[0] = 0;
	g_io_stream_close(G_IO_STREAM(caller), NULL, NULL);
	g_clear_object(&caller);
	expect(says("again in 5 s"), "a link that is lost is made again after 5 seconds");
	expect(is_called(1) && comes("|40{"), "and says again who it is");
	g_strlcpy(http_answer, "HTTP/1.1 502 Bad Gateway\r\n\r\n", sizeof(http_answer));
	g_io_stream_close(G_IO_STREAM(caller), NULL, NULL);
	g_clear_object(&caller);
	expect(says("502 Bad Gateway; again in 20 s"), "a server that is down is said, and left longer");
	http_answer[0] = 0;
	heard[0] = 0;
	comes("|40{");
	welcome();
	expect(says("ON THE LIST"), "and the station is on the list when it is back");
	reporter_link_hurry(HURRY_SILENCE);
	send("2");
	expect(says("nothing comes from the server"), "a link gone silent is lost");
	reporter_link_hurry(HURRY);
	heard[0] = 0;
	comes("|40{");
	send("44{\"message\":\"callsign, version and grid_square are required\"}");
	expect(says("refused by the server: callsign, version and grid_square are required"),
		"a refusal is shown");
	calls = 0;
	pass(A_MOMENT_US);
	pass(A_MOMENT_US);
	expect(calls == 0, "and not tried again");
	heard[0] = 0;
	reporter_took("MYCALLSIGN", "N1CALL");
	expect(comes("\"callsign\":\"N1CALL\""), "until the callsign is another");
	send_bytes("\x81\xff\xff\xff\xff\xff\xff\xff\xff\xff", 10);
	expect(says("not understood"), "a frame that cannot be is the end of the link");
	calls = 0;
	reporter_switch();
	pass(A_MOMENT_US);
	expect(calls == 0 && !strcmp(reporter_status(), "OFF"), "switched OFF, it stays off");
	g_file_get_contents(settings, &file, NULL, NULL);
	expect(strstr(file, "on=false") != NULL && strstr(file, address) != NULL,
		"the file has it, and keeps what else was in it");
	g_free(file);
	expect(changes > 0, "the window was told of the changes");
}

int main(void) {
	GError *error = NULL;
	guint16 port;
	char *folder = g_dir_make_tmp("test_reporter_XXXXXX", NULL);
	char *text;

	setvbuf(stdout, NULL, _IOLBF, 0);
	service = g_socket_service_new();
	port = g_socket_listener_add_any_inet_port(G_SOCKET_LISTENER(service), NULL, &error);
	if (port == 0) {
		printf("test_reporter: no port to listen on\n");
		return 1;
	}
	g_signal_connect(service, "incoming", G_CALLBACK(on_call), NULL);
	come = g_byte_array_new();
	g_timeout_add(5, wake, NULL);
	g_snprintf(address, sizeof(address), "http://127.0.0.1:%d", port);
	settings = g_build_filename(folder, "freedv.ini", NULL);
	text = g_strdup_printf("[reporter]\nserver=%s\n", address);
	g_file_set_contents(settings, text, -1, NULL);
	g_free(text);
	reporter_begin(settings, note_change, note_asked);

	printf("test_reporter\n");
	test_when();
	test_reports();
	test_leaving();
	test_trouble();
	reporter_end();
	g_unlink(settings);
	g_rmdir(folder);
	if (checks_failed != 0) {
		printf("test_reporter: %d FAILED\n", checks_failed);
		return 1;
	}
	printf("test_reporter: all passed\n");
	return 0;
}
