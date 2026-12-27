// SPDX-License-Identifier: GPL-3.0-or-later
//
// countries.c — the continent and CQ zone a callsign is in, from the country
// file that logging programs share, AD1C's cty.dat of country-files.com.
//
// Written on 25 December 2026 for KK4DAS's display of DX spots, which are to
// be chosen by where the station that heard the DX is. A spot has only its
// callsign.
//
// The file has a line for each country and under it the prefixes that are
// that country's, and the callsigns that are and do not look it:
//
//     United States:   05:  08:  NA:   37.60:    91.87:     5.0:  K:
//         AA,K,N,W,=NH7RO/M,K0(4)[7],=W1AW/KG4;
//
// The numbers are the CQ zone and the ITU zone, then the continent. A name
// after "=" is a whole callsign, any other the beginning of one. After it
// may come what differs from the country's own, the CQ zone in ( ), the ITU
// zone in [ ], the place in < >, the continent in { } and the clock in ~ ~;
// the CQ zone and the continent are taken and the rest passed over.
//
// countries_find() looks for the whole callsign, and then for the longest
// beginning of it that is in the file. Before that:
//
//   - what follows a "-" goes: a skimmer signs its spots W3LPL-#.
//   - a callsign with /P, /QRP and the like after it is looked for without.
//   - with a figure after it, W1AW/4, it is in that call area: W4AW.
//   - with a prefix, EA8/DL1ABC or W1AW/KH6, it is where the prefix, the
//     shorter part, says.
//   - /MM and /AM, at sea and in the air, are in no country.
//   - KG4 is Guantanamo Bay with two letters after it, KG4AB, and the United
//     States with one or three, as the FCC gives them out.
//
// It is as right as the file. The file goes by the callsign, and a station
// that has moved and kept its own is where it was, unless it is listed.
//
// The file is not in the repository; countries_load() says -1 where there is
// none, and nothing is then found. There is no GTK here, so that the tests
// can run it alone.

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "countries.h"

#define CALLSIGN_ROOM 16
#define FILE_LINE_ROOM 512
#define ENTRIES_AT_FIRST 4096
#define COUNTRY_FIELDS 4
#define ZONE_FIELD 1
#define CONTINENT_FIELD 3
#define HIGHEST_CQ_ZONE 40
#define GUANTANAMO "KG4"
#define GUANTANAMO_LENGTH 5
#define NOT_GUANTANAMO "K4"

struct entry {
	char name[CALLSIGN_ROOM];
	struct country country;
};

struct entries {
	struct entry *entry;
	int count;
	int room;
};

static struct entries callsigns;
static struct entries prefixes;

// what may follow a callsign and says nothing of where it is
static const char *const passed_over[] = { "QRP", "QRPP", "LH", "LGT", "PM", "JOTA", "BCN" };
#define PASSED_OVER ((int)(sizeof(passed_over) / sizeof(passed_over[0])))

static int compare_entries(const void *a, const void *b) {
	return strcmp(((const struct entry *)a)->name, ((const struct entry *)b)->name);
}

static int add_entry(struct entries *to, const char *name, const struct country *country) {
	struct entry *bigger;
	int room;

	if (name[0] == 0 || strlen(name) >= CALLSIGN_ROOM)
		return 0;
	if (to->count == to->room) {
		room = to->room * 2;
		if (room == 0)
			room = ENTRIES_AT_FIRST;
		bigger = realloc(to->entry, room * sizeof(*bigger));
		if (bigger == NULL)
			return -1;
		to->entry = bigger;
		to->room = room;
	}
	snprintf(to->entry[to->count].name, CALLSIGN_ROOM, "%s", name);
	to->entry[to->count].country = *country;
	to->count++;
	return 0;
}

static void forget_entries(struct entries *entries) {
	free(entries->entry);
	memset(entries, 0, sizeof(*entries));
}

void countries_forget(void) {
	forget_entries(&callsigns);
	forget_entries(&prefixes);
}

int countries_are_loaded(void) {
	return prefixes.count > 0;
}

static void set_continent(struct country *country, const char *text) {
	country->continent[0] = text[0];
	country->continent[1] = text[1];
	country->continent[2] = 0;
}

static int take_country_line(char *line, struct country *country) {
	char *field = line;
	char *end;
	int i;

	for (i = 0; i < COUNTRY_FIELDS; i++) {
		end = strchr(field, ':');
		if (end == NULL)
			return -1;
		*end = 0;
		while (*field == ' ')
			field++;
		if (i == ZONE_FIELD)
			country->cq_zone = atoi(field);
		if (i == CONTINENT_FIELD && strlen(field) == CONTINENT_ROOM - 1)
			set_continent(country, field);
		field = end + 1;
	}
	if (country->cq_zone < 1 || country->cq_zone > HIGHEST_CQ_ZONE || country->continent[0] == 0)
		return -1;
	return 0;
}

static int take_name(char *name, const struct country *country) {
	struct country own = *country;
	struct entries *to = &prefixes;
	char *zone = strchr(name, '(');
	char *continent = strchr(name, '{');

	if (zone != NULL)
		own.cq_zone = atoi(zone + 1);
	if (continent != NULL && strlen(continent) >= CONTINENT_ROOM)
		set_continent(&own, continent + 1);
	name[strcspn(name, "([<{~")] = 0;
	if (name[0] == '=') {
		to = &callsigns;
		name++;
	}
	return add_entry(to, name, &own);
}

int countries_load(const char *path) {
	char line[FILE_LINE_ROOM];
	struct country country;
	FILE *file = fopen(path, "r");
	char *rest;
	char *name;
	int has_country = 0;
	int is_out_of_room = 0;
	int count = 0;

	countries_forget();
	if (file == NULL)
		return -1;
	while (!is_out_of_room && fgets(line, sizeof(line), file) != NULL) {
		if (!isspace((unsigned char)line[0])) {
			memset(&country, 0, sizeof(country));
			has_country = take_country_line(line, &country) == 0;
			count += has_country;
			continue;
		}
		if (!has_country)
			continue;
		for (name = strtok_r(line, " \t\r\n,;", &rest); name != NULL;
				name = strtok_r(NULL, " \t\r\n,;", &rest)) {
			if (take_name(name, &country) < 0)
				is_out_of_room = 1;
		}
	}
	fclose(file);
	if (is_out_of_room || prefixes.count == 0) {
		countries_forget();
		return -1;
	}
	qsort(prefixes.entry, prefixes.count, sizeof(struct entry), compare_entries);
	if (callsigns.count > 0)
		qsort(callsigns.entry, callsigns.count, sizeof(struct entry), compare_entries);
	return count;
}

static int find_in(const struct entries *entries, const char *name, struct country *found) {
	struct entry wanted;
	const struct entry *entry;

	if (entries->count == 0)
		return 0;
	snprintf(wanted.name, sizeof(wanted.name), "%s", name);
	entry = bsearch(&wanted, entries->entry, entries->count, sizeof(wanted), compare_entries);
	if (entry == NULL)
		return 0;
	*found = entry->country;
	return 1;
}

static int find_by_beginning(const char *callsign, struct country *found) {
	char beginning[CALLSIGN_ROOM];
	int length;

	if (!strncmp(callsign, GUANTANAMO, strlen(GUANTANAMO))
			&& strlen(callsign) > strlen(GUANTANAMO)
			&& strlen(callsign) != GUANTANAMO_LENGTH)
		callsign = NOT_GUANTANAMO;
	snprintf(beginning, sizeof(beginning), "%s", callsign);
	for (length = (int)strlen(beginning); length > 0; length--) {
		beginning[length] = 0;
		if (find_in(&prefixes, beginning, found))
			return 1;
	}
	return 0;
}

static int find_plain(const char *callsign, struct country *found) {
	return find_in(&callsigns, callsign, found) || find_by_beginning(callsign, found);
}

static int says_no_place(const char *part) {
	int i;

	if (strlen(part) == 1 && isalpha((unsigned char)part[0]))
		return 1;
	for (i = 0; i < PASSED_OVER; i++) {
		if (!strcmp(part, passed_over[i]))
			return 1;
	}
	return 0;
}

static void move_to_area(char *callsign, char area) {
	int i;

	for (i = (int)strlen(callsign) - 1; i > 0; i--) {
		if (isdigit((unsigned char)callsign[i])) {
			callsign[i] = area;
			return;
		}
	}
}

int countries_find(const char *callsign, struct country *found) {
	char whole[CALLSIGN_ROOM];
	char *first = whole;
	char *second;
	char *slash;
	int i;

	for (i = 0; callsign[i] != 0 && callsign[i] != '-'; i++) {
		if (i == CALLSIGN_ROOM - 1)
			return 0;
		whole[i] = (char)toupper((unsigned char)callsign[i]);
	}
	whole[i] = 0;
	if (find_in(&callsigns, whole, found))
		return 1;

	for (slash = strrchr(whole, '/'); slash != NULL; slash = strrchr(whole, '/')) {
		if (!strcmp(slash + 1, "MM") || !strcmp(slash + 1, "AM"))
			return 0;
		if (slash[1] != 0 && !says_no_place(slash + 1))
			break;
		*slash = 0;
	}
	second = strchr(whole, '/');
	if (second == NULL)
		return find_plain(whole, found);
	*second++ = 0;
	second[strcspn(second, "/")] = 0;
	if (strlen(second) == 1 && isdigit((unsigned char)second[0])) {
		move_to_area(first, second[0]);
		return find_plain(first, found);
	}
	if (strlen(second) < strlen(first))
		return find_by_beginning(second, found);
	return find_by_beginning(first, found);
}
