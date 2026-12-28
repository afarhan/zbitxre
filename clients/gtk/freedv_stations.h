// SPDX-License-Identifier: GPL-3.0-or-later
//
// freedv_stations.h — the stations on FreeDV Reporter. See freedv_stations.c.

#pragma once

#include <glib.h>

#define FREEDV_SID_ROOM 40
#define FREEDV_CALLSIGN_ROOM 16
#define FREEDV_WORD_ROOM 12

struct freedv_station {
	char sid[FREEDV_SID_ROOM];
	char callsign[FREEDV_CALLSIGN_ROOM];
	char grid[FREEDV_WORD_ROOM];
	char sideband[FREEDV_WORD_ROOM];
	char mode[FREEDV_WORD_ROOM];
	int hz;
	int is_transmitting;
	// whom it hears, or empty if that is not known, how strong, and when it
	// said so, or 0 if it hears nobody
	char heard[FREEDV_CALLSIGN_ROOM];
	int snr_db;
	gint64 heard_us;
};

void freedv_stations_clear(void);
void freedv_stations_take(const char *json);
int freedv_stations_list(const struct freedv_station **list, int room, int near_hz,
	const char *but_callsign);
int freedv_stations_asked_to_move(const char *json, char *text, int room);
