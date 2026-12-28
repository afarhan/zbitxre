// SPDX-License-Identifier: GPL-3.0-or-later
//
// freedv_stations.c — the stations on FreeDV Reporter, from what its server
// tells a program that is on the list itself.
//
// Each thing told is a JSON array of a name and an object:
//
//     ["new_connection",{"sid":"x","callsign":"W1AW","grid_square":"FN31",...}]
//     ["freq_change",{"sid":"x","freq":14236000,"sideband":"USB",...}]
//     ["tx_report",{"sid":"x","mode":"RADEV2","transmitting":true,...}]
//     ["rx_report",{"sid":"x","callsign":"K1XYZ","snr":7,"mode":"RADEV2",...}]
//     ["remove_connection",{"sid":"x",...}]
//
// or many of them together, ["bulk_update",[[...],[...]]], as the whole list is
// on connecting. sid is the station's connection, and what the rest go by: a
// callsign may be there twice. In rx_report the callsign is of whom the station
// hears; one with no mode says that it has gone to another frequency, and hears
// nobody.
//
// The JSON is read where it lies, by walking over it: there is no JSON library
// among what the window needs, and what comes is no deeper than this. It is a
// stranger's text. What is not of the form looked for is passed over, and only
// what prints is kept, cut to its room.
//
// A station the radio cannot tune to, with no frequency or one past 30 MHz, is
// not listed. The order is the band the radio is on first, and then by frequency
// and callsign, so that a row moves only when a station comes, goes or tunes, and
// not each time somebody transmits.

#include <stdlib.h>
#include <string.h>

#include "freedv_stations.h"

#define STATIONS_MOST 1000
#define NAME_ROOM 32
#define LOWEST_HZ 500000
#define HIGHEST_HZ 30000000
#define HZ_PER_MHZ 1000000
#define UNICODE_LENGTH 6

static struct freedv_station stations[STATIONS_MOST];
static int station_count;
static int near_mhz;

/* JSON */

static const char *skip_space(const char *at) {
	while (*at == ' ' || *at == '\t' || *at == '\r' || *at == '\n')
		at++;
	return at;
}

// past the string that begins here, or NULL if it does not end
static const char *skip_string(const char *at) {
	for (at++; *at != 0; at++) {
		if (*at == '"')
			return at + 1;
		if (*at == '\\' && at[1] != 0)
			at++;
	}
	return NULL;
}

// past the value that begins here, or NULL
static const char *skip_value(const char *at) {
	int depth = 0;

	at = skip_space(at);
	while (*at != 0) {
		if (*at == '"') {
			at = skip_string(at);
			if (at == NULL)
				return NULL;
		} else if (*at == '[' || *at == '{') {
			depth++;
			at++;
		} else if (*at == ']' || *at == '}') {
			depth--;
			at++;
		} else if (depth == 0) {
			return at + strcspn(at, ",]} \t\r\n");
		} else {
			at++;
			continue;
		}
		if (depth == 0)
			return at;
	}
	return NULL;
}

// what prints of a string; an escaped character is left out
static void read_text(const char *at, char *to, int room) {
	int n = 0;

	to[0] = 0;
	if (at == NULL || *at != '"')
		return;
	for (at++; *at != 0 && *at != '"'; at++) {
		if (*at == '\\') {
			if (at[1] == 'u' && strnlen(at, UNICODE_LENGTH) == UNICODE_LENGTH)
				at += UNICODE_LENGTH - 1;
			else if (at[1] != 0)
				at++;
			continue;
		}
		if (*at >= ' ' && *at <= '~' && n < room - 1)
			to[n++] = *at;
	}
	to[n] = 0;
}

// where the value of an object's member begins, or NULL
static const char *member(const char *object, const char *wanted) {
	const char *at = skip_space(object);
	char name[NAME_ROOM];

	if (*at != '{')
		return NULL;
	at = skip_space(at + 1);
	while (*at == '"') {
		read_text(at, name, sizeof(name));
		at = skip_string(at);
		if (at == NULL)
			return NULL;
		at = skip_space(at);
		if (*at != ':')
			return NULL;
		at = skip_space(at + 1);
		if (!strcmp(name, wanted))
			return at;
		at = skip_value(at);
		if (at == NULL)
			return NULL;
		at = skip_space(at);
		if (*at != ',')
			return NULL;
		at = skip_space(at + 1);
	}
	return NULL;
}

static void member_text(const char *object, const char *name, char *to, int room) {
	read_text(member(object, name), to, room);
}

static double member_number(const char *object, const char *name) {
	const char *at = member(object, name);

	if (at == NULL)
		return 0;
	return g_ascii_strtod(at, NULL);
}

// the event's name, and where what goes with it begins, or NULL
static const char *open_event(const char *at, char *name) {
	at = skip_space(at);
	if (*at != '[')
		return NULL;
	at = skip_space(at + 1);
	read_text(at, name, NAME_ROOM);
	at = skip_value(at);
	if (at == NULL)
		return NULL;
	at = skip_space(at);
	if (*at != ',')
		return NULL;
	return skip_space(at + 1);
}

/* the stations */

static struct freedv_station *find(const char *sid) {
	int i;

	for (i = 0; i < station_count; i++) {
		if (!strcmp(stations[i].sid, sid))
			return &stations[i];
	}
	return NULL;
}

static int hz_of(const char *object, const char *name) {
	double hz = member_number(object, name);

	if (!(hz >= LOWEST_HZ && hz <= HIGHEST_HZ))
		return 0;
	return (int)hz;
}

static void add(const char *sid, const char *object) {
	struct freedv_station *s = find(sid);

	if (s == NULL) {
		if (station_count == STATIONS_MOST)
			return;
		s = &stations[station_count++];
	}
	memset(s, 0, sizeof(*s));
	g_strlcpy(s->sid, sid, sizeof(s->sid));
	member_text(object, "callsign", s->callsign, sizeof(s->callsign));
	member_text(object, "grid_square", s->grid, sizeof(s->grid));
}

static void take_heard(struct freedv_station *s, const char *object) {
	char mode[FREEDV_WORD_ROOM];

	member_text(object, "mode", mode, sizeof(mode));
	member_text(object, "callsign", s->heard, sizeof(s->heard));
	s->snr_db = (int)CLAMP(member_number(object, "snr"), -99, 99);
	s->heard_us = g_get_monotonic_time();
	if (mode[0] == 0)
		s->heard_us = 0;
}

static void take_one(const char *name, const char *object) {
	const char *transmitting;
	char sid[FREEDV_SID_ROOM];
	struct freedv_station *s;

	member_text(object, "sid", sid, sizeof(sid));
	if (sid[0] == 0)
		return;
	if (!strcmp(name, "new_connection")) {
		add(sid, object);
		return;
	}
	s = find(sid);
	if (s == NULL)
		return;
	if (!strcmp(name, "remove_connection")) {
		*s = stations[--station_count];
	} else if (!strcmp(name, "freq_change")) {
		s->hz = hz_of(object, "freq");
		member_text(object, "sideband", s->sideband, sizeof(s->sideband));
	} else if (!strcmp(name, "tx_report")) {
		member_text(object, "mode", s->mode, sizeof(s->mode));
		transmitting = member(object, "transmitting");
		s->is_transmitting = transmitting != NULL && g_str_has_prefix(transmitting, "true");
	} else if (!strcmp(name, "rx_report")) {
		take_heard(s, object);
	}
}

void freedv_stations_clear(void) {
	station_count = 0;
}

void freedv_stations_take(const char *json) {
	char name[NAME_ROOM];
	const char *at = open_event(json, name);
	const char *object;

	if (at == NULL)
		return;
	if (strcmp(name, "bulk_update")) {
		take_one(name, at);
		return;
	}
	if (*at != '[')
		return;
	at = skip_space(at + 1);
	while (*at == '[') {
		object = open_event(at, name);
		if (object != NULL)
			take_one(name, object);
		at = skip_value(at);
		if (at == NULL)
			return;
		at = skip_space(at);
		if (*at == ',')
			at = skip_space(at + 1);
	}
}

// another station would like us on its frequency, qsy_request: what to say of it
int freedv_stations_asked_to_move(const char *json, char *text, int room) {
	char name[NAME_ROOM];
	char callsign[FREEDV_CALLSIGN_ROOM];
	const char *object = open_event(json, name);
	int hz;

	if (object == NULL || strcmp(name, "qsy_request"))
		return 0;
	member_text(object, "callsign", callsign, sizeof(callsign));
	hz = hz_of(object, "frequency");
	if (callsign[0] == 0 || hz == 0)
		return 0;
	g_snprintf(text, (gulong)room, "%s asks you to come to %.4f MHz", callsign,
		hz / (double)HZ_PER_MHZ);
	return 1;
}

static int compare(const void *a, const void *b) {
	const struct freedv_station *one = *(const struct freedv_station *const *)a;
	const struct freedv_station *other = *(const struct freedv_station *const *)b;
	int is_one_far = one->hz / HZ_PER_MHZ != near_mhz;
	int is_other_far = other->hz / HZ_PER_MHZ != near_mhz;
	int order;

	if (is_one_far != is_other_far)
		return is_one_far - is_other_far;
	if (one->hz != other->hz)
		return one->hz - other->hz;
	order = strcmp(one->callsign, other->callsign);
	if (order != 0)
		return order;
	return strcmp(one->sid, other->sid);
}

// how many there are, of which as many as there is room for are put in the list
int freedv_stations_list(const struct freedv_station **list, int room, int near_hz,
		const char *but_callsign) {
	static const struct freedv_station *all[STATIONS_MOST];
	int count = 0;
	int i;

	for (i = 0; i < station_count; i++) {
		if (stations[i].hz != 0 && stations[i].callsign[0] != 0
				&& g_ascii_strcasecmp(stations[i].callsign, but_callsign))
			all[count++] = &stations[i];
	}
	near_mhz = near_hz / HZ_PER_MHZ;
	qsort(all, (size_t)count, sizeof(all[0]), compare);
	for (i = 0; i < count && i < room; i++)
		list[i] = all[i];
	return count;
}
