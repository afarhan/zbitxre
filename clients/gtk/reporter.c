// SPDX-License-Identifier: GPL-3.0-or-later
//
// reporter.c — the station on FreeDV Reporter, https://qso.freedv.org, as the
// FreeDV program puts it there. KK4DAS asked for it on 28 December 2026.
//
// While the switch is ON and the radio is in RADE1 or RADE2 the station is on the
// site's list, for anyone to see, with
//
// - MYCALLSIGN and MYGRID, the grid as long as it was typed;
// - the frequency, the sideband and the mode;
// - whether it is transmitting;
// - who it hears, and how strong, once a second while a signal is held.
//
// It is off the list on leaving the two modes, on losing the radio, and when the
// window is closed. It does not go on it until the mode has been the same for a
// little, so that a knob turned through the modes does not flash it there; and a
// frequency is sent when the dial has come to rest.
//
// Who is heard is RADE_HEARD_NOW, the callsign read in the signal now held, and
// not RADE_HEARD, which the screen shows: that one stays through a fade, in which
// another station may have begun, and what is reported here is read as heard.
// Before the callsign is known, and in RADE1, which has none, the report has an
// empty one, as FreeDV's does.
//
// The role is report, the server's for a program that reports and is told of the
// others, who go to freedv_stations.c for the list on the screen. They are
// forgotten when the link is, since the server tells all of them again. One of them
// may ask this station to come to its frequency; that is said on the screen, and
// nothing is done of itself.
//
// The switch is the window's and not the radio's, as the login at QRZ.com is, and
// is OFF until it is turned on. It is kept in ~/.config/zbitx/freedv.ini:
//
//     [reporter]
//     on=true
//
// There may be a server=, in the form reporter_link.c takes, for trying it
// without qso.freedv.org.

#include <gio/gio.h>
#include <stdlib.h>
#include <string.h>

#include "freedv_stations.h"
#include "reporter.h"
#include "reporter_link.h"

#define USUAL_SERVER "qso.freedv.org"
#define GROUP "reporter"
#define ON "on"
#define SERVER "server"
#define ONLY_THE_OWNERS_FOLDER 0700
#define VALUE_ROOM 64
#define STATUS_ROOM 320
#define JSON_ROOM 200
#define NOBODY "--"
#define HELD "SYNC "
#define PROTOCOL_VERSION 2
#define UPPER_FROM_HZ 10000000
#ifndef MODE_SETTLES_MS
#define MODE_SETTLES_MS 2000
#endif
#ifndef DIAL_SETTLES_MS
#define DIAL_SETTLES_MS 1000
#endif
#ifndef HEARD_EVERY_MS
#define HEARD_EVERY_MS 1000
#endif

static char *file_path;
static char *server;
static void (*changed)(void);
static void (*asked)(const char *said);
static int is_on;
static char status[STATUS_ROOM] = "OFF";

// what the radio has said
static char callsign[VALUE_ROOM];
static char grid[VALUE_ROOM];
static char mode[VALUE_ROOM];
static char held[VALUE_ROOM];
static char heard[VALUE_ROOM];
static int is_transmitting;
static int dial_hz;

static char *reported_as;
static guint mode_timer;
static guint dial_timer;
static guint heard_timer;

static void set_status(const char *text) {
	if (!strcmp(text, status))
		return;
	g_strlcpy(status, text, sizeof(status));
	if (changed != NULL)
		changed();
}

static void stop_timer(guint *timer) {
	if (*timer != 0)
		g_source_remove(*timer);
	*timer = 0;
}

/* the reports */

static const char *mode_name(void) {
	if (!strcmp(mode, "RADE1"))
		return "RADEV1";
	if (!strcmp(mode, "RADE2"))
		return "RADEV2";
	return NULL;
}

static void report_dial(void) {
	const char *sideband = "USB";
	char json[JSON_ROOM];

	// as core_sdr.c has it: modem_rade.c says why
	if (!strcmp(mode, "RADE1") && dial_hz < UPPER_FROM_HZ)
		sideband = "LSB";
	g_snprintf(json, sizeof(json), "{\"freq\":%d,\"sideband\":\"%s\"}", dial_hz, sideband);
	reporter_link_send("freq_change", json);
}

static void report_transmitting(void) {
	const char *said = "false";
	char json[JSON_ROOM];

	if (is_transmitting)
		said = "true";
	g_snprintf(json, sizeof(json), "{\"mode\":\"%s\",\"transmitting\":%s}", mode_name(), said);
	reporter_link_send("tx_report", json);
}

static gboolean report_heard(gpointer unused) {
	const char *name = heard;
	char json[JSON_ROOM];

	(void)unused;
	if (is_transmitting || !g_str_has_prefix(held, HELD))
		return G_SOURCE_CONTINUE;
	if (!strcmp(name, NOBODY))
		name = "";
	g_snprintf(json, sizeof(json), "{\"callsign\":\"%s\",\"mode\":\"%s\",\"snr\":%d}", name,
		mode_name(), atoi(held + strlen(HELD)));
	reporter_link_send("rx_report", json);
	return G_SOURCE_CONTINUE;
}

static void take_link_state(enum reporter_link_state state, const char *said) {
	char text[STATUS_ROOM];

	if (state == REPORTER_LINK_OFF)
		return;
	stop_timer(&heard_timer);
	if (state != REPORTER_LINK_ON) {
		freedv_stations_clear();
		set_status(said);
		return;
	}
	report_dial();
	report_transmitting();
	heard_timer = g_timeout_add(HEARD_EVERY_MS, report_heard, NULL);
	g_snprintf(text, sizeof(text), "ON THE LIST as %s, %s", callsign, grid);
	set_status(text);
}

static void take_event(const char *json) {
	char text[STATUS_ROOM];

	if (asked != NULL && freedv_stations_asked_to_move(json, text, sizeof(text)))
		asked(text);
	freedv_stations_take(json);
}

/* on the list, and off it */

static void leave_list(void) {
	stop_timer(&mode_timer);
	stop_timer(&dial_timer);
	stop_timer(&heard_timer);
	if (reported_as == NULL)
		return;
	g_clear_pointer(&reported_as, g_free);
	reporter_link_stop();
	freedv_stations_clear();
}

static char *who_this_is(void) {
	return g_strdup_printf("{\"role\":\"report\",\"callsign\":\"%s\",\"grid_square\":\"%s\","
		"\"version\":\"zbitxre\",\"rx_only\":false,\"os\":\"linux\",\"protocol_version\":%d}",
		callsign, grid, PROTOCOL_VERSION);
}

static gboolean on_mode_settled(gpointer unused) {
	(void)unused;
	mode_timer = 0;
	reported_as = who_this_is();
	reporter_link_start(server, reported_as, take_link_state, take_event);
	return G_SOURCE_REMOVE;
}

// after anything has changed that the list depends on
static void look_again(void) {
	char *who;
	int is_same;

	if (!is_on) {
		leave_list();
		set_status("OFF");
		return;
	}
	if (mode_name() == NULL) {
		leave_list();
		set_status("waits for RADE1 or RADE2");
		return;
	}
	if (callsign[0] == 0 || grid[0] == 0) {
		leave_list();
		set_status("needs MYCALLSIGN and MYGRID, in SET");
		return;
	}
	if (dial_hz == 0)
		return;
	if (reported_as != NULL) {
		who = who_this_is();
		is_same = !strcmp(who, reported_as);
		g_free(who);
		if (is_same)
			return;
		leave_list();
	}
	stop_timer(&mode_timer);
	mode_timer = g_timeout_add(MODE_SETTLES_MS, on_mode_settled, NULL);
	set_status("connecting");
}

/* what the radio says */

// what goes into the JSON has nothing in it that would end a text there
static int keep(char *to, const char *value) {
	char kept[VALUE_ROOM];
	int n = 0;

	for (; *value != 0 && n < VALUE_ROOM - 1; value++) {
		if (g_ascii_isalnum(*value) || strchr(" /-+", *value) != NULL)
			kept[n++] = *value;
	}
	kept[n] = 0;
	if (!strcmp(kept, to))
		return 0;
	g_strlcpy(to, kept, VALUE_ROOM);
	return 1;
}

static gboolean on_dial_settled(gpointer unused) {
	(void)unused;
	dial_timer = 0;
	report_dial();
	return G_SOURCE_REMOVE;
}

void reporter_tuned(int hz) {
	int was_hz = dial_hz;

	if (hz == dial_hz || file_path == NULL)
		return;
	dial_hz = hz;
	if (was_hz == 0) {
		look_again();
		return;
	}
	if (reported_as == NULL)
		return;
	stop_timer(&dial_timer);
	dial_timer = g_timeout_add(DIAL_SETTLES_MS, on_dial_settled, NULL);
}

static void take_mode(const char *value) {
	int was_listed = reported_as != NULL;

	if (!keep(mode, value))
		return;
	held[0] = 0;
	heard[0] = 0;
	look_again();
	// from one of the two to the other
	if (was_listed && reported_as != NULL) {
		report_transmitting();
		report_dial();
	}
}

void reporter_took(const char *name, const char *value) {
	int was_transmitting = is_transmitting;

	if (file_path == NULL)
		return;
	if (!strcmp(name, "MODE"))
		take_mode(value);
	if (!strcmp(name, "MYCALLSIGN") && keep(callsign, value))
		look_again();
	if (!strcmp(name, "MYGRID") && keep(grid, value))
		look_again();
	if (!strcmp(name, "RADE_STATUS"))
		keep(held, value);
	if (!strcmp(name, "RADE_HEARD_NOW"))
		keep(heard, value);
	if (strcmp(name, "TX"))
		return;
	is_transmitting = !strcmp(value, "ON");
	if (reported_as != NULL && is_transmitting != was_transmitting)
		report_transmitting();
}

// everything is said afresh when the radio is found again
void reporter_radio_lost(void) {
	if (file_path == NULL)
		return;
	leave_list();
	mode[0] = 0;
	held[0] = 0;
	heard[0] = 0;
	dial_hz = 0;
	is_transmitting = 0;
	look_again();
}

/* the switch */

static int save(void) {
	GKeyFile *file = g_key_file_new();
	char *folder = g_path_get_dirname(file_path);
	int is_saved;

	g_key_file_load_from_file(file, file_path, G_KEY_FILE_KEEP_COMMENTS, NULL);
	g_key_file_set_boolean(file, GROUP, ON, is_on);
	g_mkdir_with_parents(folder, ONLY_THE_OWNERS_FOLDER);
	is_saved = g_key_file_save_to_file(file, file_path, NULL);
	g_free(folder);
	g_key_file_free(file);
	return is_saved;
}

// whether it could be kept
int reporter_switch(void) {
	is_on = !is_on;
	look_again();
	return save();
}

int reporter_is_on(void) {
	return is_on;
}

int reporter_is_listed(void) {
	return reported_as != NULL && reporter_link_state() == REPORTER_LINK_ON;
}

const char *reporter_status(void) {
	return status;
}

void reporter_begin(const char *path, void (*tell_changed)(void),
		void (*tell_asked)(const char *said)) {
	GKeyFile *file = g_key_file_new();

	file_path = g_strdup(path);
	if (g_key_file_load_from_file(file, path, G_KEY_FILE_NONE, NULL)) {
		is_on = g_key_file_get_boolean(file, GROUP, ON, NULL);
		server = g_key_file_get_string(file, GROUP, SERVER, NULL);
	}
	g_key_file_free(file);
	if (server == NULL || server[0] == 0) {
		g_free(server);
		server = g_strdup(USUAL_SERVER);
	}
	look_again();
	changed = tell_changed;
	asked = tell_asked;
}

void reporter_end(void) {
	changed = NULL;
	asked = NULL;
	leave_list();
}
