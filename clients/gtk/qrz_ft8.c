// SPDX-License-Identifier: GPL-3.0-or-later
//
// qrz_ft8.c — the contacts FT8 logged by itself, looked up on QRZ.com and filled
// in, as KK4DAS asked on 27 December 2026. Nobody touches anything for it, and
// the logbook's window need not be open.
//
// The radio knows which entries are to be looked up. It is asked with logwants
// when the window has reached it, and says LOG_WANT 973 W1AW FN31 for each, and
// again for each that is logged from then on; log_requests.c describes it. They
// are looked up one after another, a moment apart. What QRZ has goes back with
// logfill, which writes only where there is nothing yet, and logdone says that
// the entry is done with. It is done with, too, if QRZ does not know the
// callsign or if there is none in it.
//
// If QRZ cannot be reached nothing is said to the radio, and the entry is tried
// again after a minute, then two, and so on doubling to half an hour. If there
// is no login, or QRZ refuses it, all is dropped until another is given: the
// radio still knows what it wants, and is then asked again. So it is after the
// window or the internet was away.

#include <glib.h>
#include <stdio.h>
#include <string.h>

#include "qrz.h"
#include "qrz_ft8.h"

#ifndef RETRY_FIRST_S
#define RETRY_FIRST_S 60
#endif
#define RETRY_LONGEST_S 1800
#define BETWEEN_TWO_MS 500
#define LINE_ROOM 96
#define NO_ENTRY 0

struct want {
	int id;
	char callsign[QRZ_CALL_ROOM];
	char grid[QRZ_DETAIL_ROOM];
};

static void (*send_to_radio)(const char *word, const char *rest);
static GQueue wants = G_QUEUE_INIT;
// the one being looked up, NO_ENTRY if none is
static struct want now;
static guint timer;
static int retry_s = RETRY_FIRST_S;

static void look_up_soon(int ms);

static void forget_the_wants(void) {
	g_queue_foreach(&wants, (GFunc)(void (*)(void))g_free, NULL);
	g_queue_clear(&wants);
	if (timer != 0)
		g_source_remove(timer);
	timer = 0;
}

static void fill_in(const struct qrz_answer *answer) {
	static const char *const names[] = { "GRID", "STATE", "QTH", "NAME" };
	struct qrz_details details;
	char line[LINE_ROOM];
	const char *value;
	int i;

	qrz_answer_details(answer, now.callsign, now.grid, &details);
	for (i = 0; i < (int)G_N_ELEMENTS(names); i++) {
		value = qrz_detail_named(&details, names[i]);
		if (value[0] == 0)
			continue;
		snprintf(line, sizeof(line), "%d %s %s", now.id, names[i], value);
		send_to_radio("logfill", line);
	}
}

static void say_done(void) {
	char line[LINE_ROOM];

	snprintf(line, sizeof(line), "%d", now.id);
	send_to_radio("logdone", line);
	now.id = NO_ENTRY;
}

static void on_looked_up(enum qrz_result result, const struct qrz_answer *answer,
		const char *said, void *unused) {
	struct want *again;

	(void)said;
	(void)unused;
	if (result == QRZ_FOUND || result == QRZ_NOT_FOUND) {
		if (result == QRZ_FOUND)
			fill_in(answer);
		say_done();
		retry_s = RETRY_FIRST_S;
		look_up_soon(BETWEEN_TWO_MS);
		return;
	}
	if (result == QRZ_NO_LOGIN || result == QRZ_REFUSED) {
		now.id = NO_ENTRY;
		forget_the_wants();
		return;
	}
	again = g_new(struct want, 1);
	*again = now;
	now.id = NO_ENTRY;
	g_queue_push_head(&wants, again);
	look_up_soon(retry_s * 1000);
	retry_s = MIN(2 * retry_s, RETRY_LONGEST_S);
}

static gboolean on_time_to_look_up(gpointer unused) {
	struct want *next;
	char home[QRZ_CALL_ROOM];

	(void)unused;
	timer = 0;
	if (now.id != NO_ENTRY)
		return G_SOURCE_REMOVE;
	next = g_queue_pop_head(&wants);
	if (next == NULL)
		return G_SOURCE_REMOVE;
	now = *next;
	g_free(next);
	if (qrz_home_call(now.callsign, home, sizeof(home))) {
		qrz_look_up(home, on_looked_up, NULL);
		return G_SOURCE_REMOVE;
	}
	say_done();
	look_up_soon(BETWEEN_TWO_MS);
	return G_SOURCE_REMOVE;
}

static void look_up_soon(int ms) {
	if (timer == 0)
		timer = g_timeout_add(ms, on_time_to_look_up, NULL);
}

void qrz_ft8_begin(void (*send)(const char *word, const char *rest)) {
	send_to_radio = send;
}

// the radio is there, or there is a login: whatever it wants is asked for afresh
void qrz_ft8_ask_the_radio(void) {
	forget_the_wants();
	retry_s = RETRY_FIRST_S;
	if (qrz_has_login())
		send_to_radio("logwants", "");
}

static int is_wanted_already(int id) {
	const GList *at;

	if (now.id == id)
		return 1;
	for (at = wants.head; at != NULL; at = at->next) {
		if (((const struct want *)at->data)->id == id)
			return 1;
	}
	return 0;
}

// "973 W1AW FN31", or without a grid
static void take_a_want(const char *value) {
	struct want want = { 0 };
	struct want *kept;

	if (sscanf(value, "%d %15s %15s", &want.id, want.callsign, want.grid) < 2
			|| want.id <= NO_ENTRY || is_wanted_already(want.id) || !qrz_has_login())
		return;
	kept = g_new(struct want, 1);
	*kept = want;
	g_queue_push_tail(&wants, kept);
	look_up_soon(BETWEEN_TWO_MS);
}

// a line the radio sent: 1 if it is of this. That the radio would not have
// something filled in is nothing to trouble the operator with: the entry was
// deleted meanwhile, or another window has done it
int qrz_ft8_took(const char *name, const char *value) {
	if (!strcmp(name, "LOG_WANT")) {
		take_a_want(value);
		return 1;
	}
	return !strcmp(name, "ERROR") && (g_str_has_prefix(value, "logfill ")
		|| g_str_has_prefix(value, "logdone ") || g_str_has_prefix(value, "logwants"));
}

int qrz_ft8_waiting(void) {
	return (int)g_queue_get_length(&wants) + (now.id != NO_ENTRY);
}
