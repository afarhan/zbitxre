// SPDX-License-Identifier: GPL-3.0-or-later
//
// qso_call.c — whether a callsign just heard goes into the log's CALL. KK4DAS
// asked on 28 December 2026 that the log have the callsign of the station one is
// in a QSO with. RADE2 is the mode that hears callsigns while one talks; FT8 logs
// its contacts by itself.
//
// Before a contact CALL follows whoever is heard. The first station heard after
// this one has transmitted is the one that answers it, and stays: others who are
// heard after that, in a net or beside the contact, do not take its place. It is
// so until the entry is saved or wiped, or the radio is tuned more than
// SAME_PLACE_HZ away and somebody is heard there.
//
// What the operator does comes first:
//
//     a callsign typed is never replaced;
//     a station tapped in FreeDV's list is only who the operator means to
//     call, and is replaced if another is heard;
//     once a report or anything else of the entry is filled in, CALL
//     stays, or one station's report would be logged with another's callsign.
//
// A station still talking after its entry is saved, to say goodbye, is not put in
// again: the next contact would find CALL taken. It may be when another has been
// heard, or on another frequency.
//
// When the window reaches a radio, whom it hears may be told before what is in
// CALL. Nothing is put there until that is known.

#include <glib.h>
#include <stdlib.h>
#include <string.h>

#include "qso_call.h"

#define CALLSIGN_ROOM 64
#define SAME_PLACE_HZ 1000

static char call[CALLSIGN_ROOM];
static int is_call_known;
// the operator's, which is not replaced
static int is_held;
// the station that answered, and where
static int is_settled;
static int call_hz;
static int has_sent;
static int sent_hz;
// the station whose entry was last saved or wiped, and where
static char done_with[CALLSIGN_ROOM];
static int done_hz;

static int is_near(int hz, int other_hz) {
	return abs(hz - other_hz) <= SAME_PLACE_HZ;
}

static void put(const char *callsign, int hz) {
	g_strlcpy(call, callsign, sizeof(call));
	call_hz = hz;
	is_held = 0;
	is_settled = 0;
}

void qso_call_radio_lost(void) {
	is_call_known = 0;
}

// CALL was typed, or another client changed it, or it was cleared
void qso_call_written(const char *callsign) {
	is_call_known = 1;
	if (!g_ascii_strcasecmp(callsign, call))
		return;
	if (callsign[0] == 0) {
		g_strlcpy(done_with, call, sizeof(done_with));
		done_hz = call_hz;
		has_sent = 0;
	}
	put(callsign, call_hz);
	is_held = callsign[0] != 0;
}

void qso_call_chosen(const char *callsign, int hz) {
	put(callsign, hz);
	has_sent = 0;
}

void qso_call_entry_begun(void) {
	is_held = call[0] != 0;
}

void qso_call_sent(int hz) {
	has_sent = 1;
	sent_hz = hz;
}

// whether it is to be put in CALL
int qso_call_heard(const char *callsign, int hz) {
	int is_answer = has_sent && is_near(hz, sent_hz);
	int is_same = !g_ascii_strcasecmp(callsign, call);

	if (!is_call_known || callsign[0] == 0 || is_held)
		return 0;
	if (is_settled && is_near(hz, call_hz))
		return 0;
	if (!g_ascii_strcasecmp(callsign, done_with) && is_near(hz, done_hz))
		return 0;
	done_with[0] = 0;
	put(callsign, hz);
	is_settled = is_answer;
	return !is_same;
}
