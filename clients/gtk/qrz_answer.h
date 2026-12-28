// SPDX-License-Identifier: GPL-3.0-or-later
//
// qrz_answer.h — what QRZ.com answers, read, and what of it goes into the
// logbook. See qrz_answer.c.

#pragma once

#define QRZ_TEXT_ROOM 128
// as much as the radio keeps of a detail
#define QRZ_DETAIL_ROOM 64
#define QRZ_CALL_ROOM 16

struct qrz_answer {
	// of the session
	char key[QRZ_TEXT_ROOM];
	char error[QRZ_TEXT_ROOM];
	char message[QRZ_TEXT_ROOM];
	char subscribed_until[QRZ_TEXT_ROOM];
	// of the station
	char call[QRZ_TEXT_ROOM];
	char first_name[QRZ_TEXT_ROOM];
	char last_name[QRZ_TEXT_ROOM];
	char town[QRZ_TEXT_ROOM];
	char state[QRZ_TEXT_ROOM];
	char grid[QRZ_TEXT_ROOM];
	char grid_from[QRZ_TEXT_ROOM];
};

// each empty if it is not known
struct qrz_details {
	char grid[QRZ_DETAIL_ROOM];
	char state[QRZ_DETAIL_ROOM];
	char qth[QRZ_DETAIL_ROOM];
	char name[QRZ_DETAIL_ROOM];
};

int qrz_answer_read(const char *text, long length, struct qrz_answer *answer);
int qrz_answer_is_subscribed(const struct qrz_answer *answer);
int qrz_home_call(const char *callsign, char *home, int room);
int qrz_is_grid(const char *text);
int qrz_answer_details(const struct qrz_answer *answer, const char *callsign,
	const char *grid_known, struct qrz_details *details);
const char *qrz_detail_named(const struct qrz_details *details, const char *name);
