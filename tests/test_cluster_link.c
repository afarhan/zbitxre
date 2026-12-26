// SPDX-License-Identifier: GPL-3.0-or-later
//
// test_cluster_link.c — clients/gtk/cluster_link.c against a pretend cluster
// in this same program, on a port of the loopback address that the system
// picks: the login, lines cut in pieces, telnet's commands, a link that is
// lost, one that goes silent, and one that is refused.
//
// No real cluster is reached, and the callsign is a made-up one. The link's
// waits are made shorter with cluster_link_hurry(), but for the login's.

#include <gio/gio.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cluster_link.h"

#define CALL "N0CALL"
#define GIVEN_UP_AFTER_US (15 * G_USEC_PER_SEC)
#define TEXT_ROOM 8192
#define HURRY 100
#define HURRY_SILENCE 1000
#define A_MOMENT_US 300000
#define LONG_LINE 5000

static int checks_failed;
static GSocketService *service;
static char host[CLUSTER_HOST_ROOM];

// the pretend cluster's end
static GSocketConnection *caller;
static int calls;
static char heard[TEXT_ROOM];

// what the link gave
static char lines[TEXT_ROOM];
static char said[TEXT_ROOM];
static int is_stopped_by_line;

static void expect(int ok, const char *what) {
	if (ok) {
		printf("  ok      %s\n", what);
		return;
	}
	printf("  FAILED  %s\n", what);
	printf("          heard \"%s\" lines \"%s\" said \"%s\"\n", heard, lines, said);
	checks_failed++;
}

static void take_line(const char *line) {
	g_strlcat(lines, line, sizeof(lines));
	g_strlcat(lines, "|", sizeof(lines));
	if (is_stopped_by_line)
		cluster_link_stop();
}

static void take_state(enum cluster_state state, const char *text) {
	(void)state;
	g_strlcpy(said, text, sizeof(said));
}

static gboolean on_call(GSocketService *from, GSocketConnection *made, GObject *source,
		gpointer unused) {
	(void)from;
	(void)source;
	(void)unused;
	g_set_object(&caller, made);
	g_socket_set_blocking(g_socket_connection_get_socket(caller), FALSE);
	calls++;
	return TRUE;
}

static void listen_to_caller(void) {
	char bytes[TEXT_ROOM];
	gssize count;

	if (caller == NULL)
		return;
	count = g_socket_receive(g_socket_connection_get_socket(caller), bytes,
		sizeof(bytes) - 1, NULL, NULL);
	if (count <= 0)
		return;
	bytes[count] = 0;
	g_strlcat(heard, bytes, sizeof(heard));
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

static int comes(const char *in, const char *wanted) {
	gint64 end = g_get_monotonic_time() + GIVEN_UP_AFTER_US;

	while (strstr(in, wanted) == NULL && g_get_monotonic_time() < end)
		turn();
	return strstr(in, wanted) != NULL;
}

static int is_in(enum cluster_state wanted) {
	gint64 end = g_get_monotonic_time() + GIVEN_UP_AFTER_US;

	while (cluster_link_state() != wanted && g_get_monotonic_time() < end)
		turn();
	return cluster_link_state() == wanted;
}

static int is_called(int times) {
	gint64 end = g_get_monotonic_time() + GIVEN_UP_AFTER_US;

	while (calls < times && g_get_monotonic_time() < end)
		turn();
	return calls >= times;
}

static void send_bytes(const char *bytes, int count) {
	g_socket_send(g_socket_connection_get_socket(caller), bytes, count, NULL, NULL);
}

static void send(const char *text) {
	send_bytes(text, (int)strlen(text));
}

static void hang_up(void) {
	g_io_stream_close(G_IO_STREAM(caller), NULL, NULL);
	g_clear_object(&caller);
}

static void begin(const char *commands, int hurry) {
	cluster_link_stop();
	g_clear_object(&caller);
	calls = 0;
	heard[0] = 0;
	lines[0] = 0;
	cluster_link_hurry(hurry);
	cluster_link_start(host, CALL, commands, take_line, take_state);
	if (!is_called(1))
		expect(0, "the link calls the cluster");
}

static void check_login(void) {
	static const char telnet[] = "\xff\xfb\x01\xff\xfa\x18\x01\n\xff\xf0Wel\xff\xfd\x03" "come\r\n";
	gint64 asked;

	printf(" logging in\n");
	begin(" SET/FT8 ;; dx 14025 K1ABC; ANN hello;set/skimmer", 1);
	send_bytes(telnet, sizeof(telnet) - 1);
	expect(comes(lines, "Welcome|"), "telnet's commands are taken out of the greeting");
	expect(heard[0] == 0, "nothing is sent until it is asked for");
	asked = g_get_monotonic_time();
	send("Please enter your call: ");
	expect(comes(heard, CALL "\r\n") && g_get_monotonic_time() - asked < 2 * G_USEC_PER_SEC,
		"the callsign is given when asked for, with no line end after the question");
	send("Hello " CALL "\r\n");
	expect(is_in(CLUSTER_ON), "it is then connected");
	expect(comes(heard, "SH/DX/100\r\n")
			&& !strcmp(heard, CALL "\r\nSET/FT8\r\nset/skimmer\r\nSH/DX/100\r\n"),
		"the owner's commands are sent, and no spot or announcement, and then "
		"the last spots are asked for");
	expect(!cluster_link_send("DX 14025.0 A1AA\r\nDX 14025.0 A1BB") && !cluster_link_send(""),
		"two lines are not sent as one, nor none");
	heard[0] = 0;
	expect(cluster_link_send("DX 14025.0 A1AA CW") && comes(heard, "CW\r\n")
			&& !strcmp(heard, "DX 14025.0 A1AA CW\r\n"), "the owner's spot is sent, once");
	hang_up();
	is_in(CLUSTER_WAITING);
	expect(!cluster_link_send("DX 14025.0 A1AA CW"), "and with no link it is not");
}

static void check_lines(void) {
	char long_line[LONG_LINE + 3];

	printf(" lines\n");
	begin("", HURRY);
	send("login: ");
	is_in(CLUSTER_ON);
	lines[0] = 0;
	send("DX de K1ABC:  140");
	pass(A_MOMENT_US);
	expect(lines[0] == 0, "half a line is not given");
	send("25.0 JA1ABC CW 1432Z\a\a\r");
	send("\n\r\nDX de K2ABC: 7");
	expect(comes(lines, "1432Z|") && !strcmp(lines, "DX de K1ABC:  14025.0 JA1ABC CW 1432Z|"),
		"it is given whole when the rest has come, and once, without its bells");
	lines[0] = 0;
	send("010.0 A 1433Z\nDX de K3ABC: 7011.0 B 1433Z\n" CALL " de X 1433Z > DX de K4ABC: 7012.0 C\n");
	expect(comes(lines, " C|") && !strcmp(lines, "DX de K2ABC: 7010.0 A 1433Z|"
			"DX de K3ABC: 7011.0 B 1433Z|DX de K4ABC: 7012.0 C|"),
		"several at once are several, and a prompt before a spot is left out");
	memset(long_line, 'x', LONG_LINE);
	strcpy(long_line + LONG_LINE, "\n");
	lines[0] = 0;
	send(long_line);
	send("after\n");
	expect(comes(lines, "|after|") && strlen(lines) == CLUSTER_LINE_ROOM - 1 + strlen("|after|"),
		"a line far too long is cut, and the next is whole");
}

static void check_lost(void) {
	printf(" when it is lost\n");
	begin("", HURRY);
	expect(comes(heard, CALL), "a cluster that asks nothing is given the callsign all the same");
	send("Sorry, " CALL " is on already");
	pass(A_MOMENT_US / 10);
	hang_up();
	expect(is_in(CLUSTER_WAITING) && strstr(said, "is on already; again in 30 s") != NULL,
		"the cluster's last words are said, and when it is tried again");
	expect(is_called(2), "and it is");
	hang_up();
	expect(is_in(CLUSTER_WAITING) && strstr(said, "again in 60 s") != NULL,
		"lost again soon, the wait is twice as long");
	is_called(3);
	hang_up();
	is_in(CLUSTER_WAITING);
	is_called(4);
	hang_up();
	is_in(CLUSTER_WAITING);
	is_called(5);
	hang_up();
	expect(is_in(CLUSTER_WAITING) && strstr(said, "again in 300 s") != NULL,
		"and never longer than five minutes");
	is_called(6);
	send("login: ");
	is_in(CLUSTER_ON);
	pass(4 * G_USEC_PER_SEC);
	hang_up();
	expect(is_in(CLUSTER_WAITING) && strstr(said, "again in 30 s") != NULL,
		"after a link that lasted, it is 30 seconds again");

	cluster_link_stop();
	calls = 0;
	pass(A_MOMENT_US * 3);
	expect(calls == 0 && cluster_link_state() == CLUSTER_OFF, "stopped, it does not call again");
}

static void check_silence(void) {
	int length;

	printf(" silence\n");
	begin("", HURRY_SILENCE);
	send("login: ");
	expect(comes(heard, CALL "\r\nSH/DX/100\r\n\r\n"), "after a long silence an empty line is sent");
	send("prompt >\r\n");
	pass(A_MOMENT_US / 3);
	expect(cluster_link_state() == CLUSTER_ON, "answered, the link stays");
	length = (int)strlen(heard);
	expect(comes(heard + length, "\r\n") && comes(said, "nothing comes from the cluster"),
		"not answered, it is lost");
}

static void check_refused(void) {
	char nowhere[CLUSTER_HOST_ROOM];
	GSocketListener *listener;
	int port;

	printf(" what cannot be\n");
	begin("", HURRY);
	send("login: ");
	comes(heard, CALL);
	send("password: ");
	expect(is_in(CLUSTER_OFF) && strstr(said, "password") != NULL,
		"asked for a password, it stops and says so");
	calls = 0;
	pass(A_MOMENT_US * 2);
	expect(calls == 0, "and does not try again");

	begin("", HURRY);
	is_stopped_by_line = 1;
	send("one\ntwo\n");
	comes(lines, "one|");
	pass(A_MOMENT_US);
	is_stopped_by_line = 0;
	expect(!strcmp(lines, "one|") && cluster_link_state() == CLUSTER_OFF,
		"stopped by whoever takes a line, nothing more is given");

	expect(cluster_link_start(host, "", "", take_line, take_state) < 0
			&& strstr(said, "MYCALLSIGN") != NULL, "without a callsign it does not call");
	expect(cluster_link_start(host, "N0CALL\r\nBYE", "", take_line, take_state) < 0,
		"nor with one that is not a callsign");
	expect(cluster_link_start("", CALL, "", take_line, take_state) < 0, "nor without a host");

	// a port that was free a moment ago has nobody on it
	listener = g_socket_listener_new();
	port = g_socket_listener_add_any_inet_port(listener, NULL, NULL);
	g_socket_listener_close(listener);
	g_object_unref(listener);
	g_snprintf(nowhere, sizeof(nowhere), "127.0.0.1:%d", port);
	cluster_link_start(nowhere, CALL, "", take_line, take_state);
	expect(is_in(CLUSTER_WAITING), "with nobody there, it waits to try again");
	cluster_link_start("127.0.0.1:nonsense", CALL, "", take_line, take_state);
	expect(is_in(CLUSTER_WAITING), "and so with a host that is no host");
}

int main(void) {
	GInetAddress *loopback = g_inet_address_new_loopback(G_SOCKET_FAMILY_IPV4);
	GSocketAddress *any_port = g_inet_socket_address_new(loopback, 0);
	GSocketAddress *here = NULL;

	printf("cluster link:\n");
	service = g_socket_service_new();
	if (!g_socket_listener_add_address(G_SOCKET_LISTENER(service), any_port,
			G_SOCKET_TYPE_STREAM, G_SOCKET_PROTOCOL_TCP, NULL, &here, NULL)) {
		printf("cluster link: no port for the pretend cluster\n");
		return EXIT_FAILURE;
	}
	g_snprintf(host, sizeof(host), "127.0.0.1:%d",
		g_inet_socket_address_get_port(G_INET_SOCKET_ADDRESS(here)));
	g_signal_connect(service, "incoming", G_CALLBACK(on_call), NULL);
	g_timeout_add(5, wake, NULL);

	check_login();
	check_lines();
	check_lost();
	check_silence();
	check_refused();
	cluster_link_stop();
	pass(A_MOMENT_US);

	g_clear_object(&caller);
	g_object_unref(service);
	g_object_unref(here);
	g_object_unref(any_port);
	g_object_unref(loopback);
	if (checks_failed) {
		printf("cluster link: %d checks FAILED\n", checks_failed);
		return EXIT_FAILURE;
	}
	printf("cluster link: all checks passed\n");
	return EXIT_SUCCESS;
}
