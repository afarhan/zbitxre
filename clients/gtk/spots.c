// SPDX-License-Identifier: GPL-3.0-or-later
//
// spots.c — the spots a DX cluster sends: read from its lines, chosen among,
// kept, and looked for in the station's log.
//
// Written on 25 December 2026 for KK4DAS, who asked for a display of the
// cluster's spots in the desktop's window: the DX, who heard it, the
// frequency, the observation and the time, chosen by band, by mode and by
// where the station that heard it is, and marked when the DX is already in
// the log on that band and in that mode.
//
// A SPOT'S LINE
//
//     DX de W3LPL-#:   14025.0  JA1ABC       CW 23 dB 25 WPM CQ     1432Z FM19
//
// is who heard it, the frequency in kHz, the DX, the observation, the time
// in UTC and sometimes a grid or a state after it. The clusters' programs,
// DXSpider, AR-Cluster and CC Cluster, space it a little differently, so it
// is read by its words and not by its columns. spot_read() says 0 for any
// other line, and for a spot outside the radio's nine bands.
//
// A line has the hour and the minute and no date: it is the latest such
// time that is not yet to come, give or take a clock that is a little fast.
//
// A cluster asked for its last spots gives them in another form, the newest
// first, with the date, and who heard it at the end:
//
//      14025.0 JA1ABC      26-Dec-2026 1432Z CW 23 dB               <W3LPL>
//
// That is how DXSpider's Spot.pm writes it, and the others much the same. It
// is known by its date and time, which no greeting has after a frequency and
// a callsign. Such a spot is put among those already kept by its time, since
// it is older than what came before it; the others are kept as they came.
//
// TO SEND ONE
//
//     DX 14025.0 JA1ABC CW 599
//
// is the form all three take. spot_write() makes it, and says why not if the
// callsign is none, or the frequency is in none of the radio's bands.
//
// THE MODE
//
// A spot does not say its mode. It is had from, in this order:
//
//   - the observation, if there is the name of a mode in it;
//   - FT8's own frequencies, up to 3 kHz above where it is worked on a band;
//   - the part of the band it is in, by the usual plan: CW at the bottom,
//     the digital modes above it and phone at the top.
//
// The last two are guesses, and is_mode_guessed says so. In the digital
// part the mode is then not known at all, and is left empty.
//
// WHAT IS SHOWN
//
// The newest SPOTS_KEPT are kept, whatever the filter, and the filter is put
// to them each time they are shown. So a filter that is changed is seen at
// once in what has already come, and nothing need be asked of the cluster,
// whose programs each have commands of their own for it. The same spot sent
// twice is kept once.
//
// Where a station is comes from countries.c. Without its file no station is
// anywhere, and the filters by place then let every spot through. With it, a
// station that is not found is let through only by a filter that is open to
// every place.
//
// THE LOG
//
// The log is the radio's, as the ADIF records it sends for "adif", which
// server.c describes: spots_log_begin(), spots_log_take() for each record,
// and spots_log_end(), at which the new list takes the place of the old. A
// spot is in the log here if there is a contact with its DX on its band in
// its mode, and elsewhere if there is one on another band or in another
// mode. USB, LSB, AM and FM are one mode, PHONE. A station signing /P or
// /QRP is the station without it; EA8/DL1ABC is not DL1ABC.
//
// TUNING
//
// spot_tune() says where to tune for a spot, and in which of the radio's
// modes. FT8 is worked from the band's usual dial frequency when the spot is
// on it, and otherwise, as an expedition's may be, from the kHz the spot is
// in. For a mode the radio does not have it is USB, and it says so.
//
// The bands are in the order of the window's buttons. There is no GTK here,
// so that the tests can run it alone.

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "countries.h"
#include "spots.h"

#define LINE_ROOM 256
#define SPOT_BEGINS "DX de "
#define KHZ_PLACES 3
#define MHZ_PLACES 6
#define HZ_PER_KHZ 1000
#define HIGHEST_READ_HZ 1000000000
#define FT8_WIDTH_HZ 3000
#define LSB_BELOW_HZ 10000000
#define SHORTEST_CALLSIGN 3
#define TIME_LENGTH 5
#define SECONDS_A_MINUTE 60
#define SECONDS_AN_HOUR 3600
#define SECONDS_A_DAY 86400
#define HOURS_A_DAY 24
#define MINUTES_AN_HOUR 60
#define CLOCK_FAST_AT_MOST_S 600
#define DAYS_A_YEAR 365
#define FIRST_YEAR 1970
#define LAST_YEAR 2199
#define LOG_AT_FIRST 256
#define PHONE "PHONE"
#define FT8 "FT8"
#define CW "CW"

struct band {
	const char *name;
	const char *adif_name;
	int low_hz;
	int high_hz;
	int ft8_hz;
	int cw_below_hz;
	int phone_from_hz;
	const char *phone;
};

static const struct band bands[SPOT_BANDS] = {
	{ "10M", "10m", 28000000, 29700000, 28074000, 28070000, 28300000, "USB" },
	{ "12M", "12m", 24890000, 24990000, 24915000, 24915000, 24930000, "USB" },
	{ "15M", "15m", 21000000, 21450000, 21074000, 21070000, 21150000, "USB" },
	{ "17M", "17m", 18068000, 18168000, 18100000, 18095000, 18110000, "USB" },
	{ "20M", "20m", 14000000, 14350000, 14074000, 14070000, 14100000, "USB" },
	// no phone on 30 metres, and on 60 it is USB, by its rules
	{ "30M", "30m", 10100000, 10150000, 10136000, 10130000, 10150001, "USB" },
	{ "40M", "40m", 7000000, 7300000, 7074000, 7040000, 7060000, "LSB" },
	{ "60M", "60m", 5250000, 5450000, 5357000, 5250000, 5250000, "USB" },
	{ "80M", "80m", 3500000, 4000000, 3573000, 3570000, 3600000, "LSB" },
};

struct mode_word {
	const char *word;
	const char *mode;
	enum spot_kind kind;
};

static const struct mode_word mode_words[] = {
	{ "CW", CW, SPOT_CW }, { "CWR", CW, SPOT_CW },
	{ "SSB", PHONE, SPOT_PHONE }, { "USB", PHONE, SPOT_PHONE },
	{ "LSB", PHONE, SPOT_PHONE }, { "PHONE", PHONE, SPOT_PHONE },
	{ "FM", PHONE, SPOT_PHONE }, { FT8, FT8, SPOT_FT8 },
	{ "FT4", "FT4", SPOT_OTHER }, { "FT2", "FT2", SPOT_OTHER },
	{ "RTTY", "RTTY", SPOT_OTHER }, { "JTTY", "JTTY", SPOT_OTHER },
	{ "PSK", "PSK", SPOT_OTHER }, { "PSK31", "PSK", SPOT_OTHER },
	{ "PSK63", "PSK", SPOT_OTHER }, { "BPSK31", "PSK", SPOT_OTHER },
	{ "JS8", "JS8", SPOT_OTHER }, { "JT65", "JT65", SPOT_OTHER },
	{ "JT9", "JT9", SPOT_OTHER }, { "SSTV", "SSTV", SPOT_OTHER },
	{ "OLIVIA", "OLIVIA", SPOT_OTHER }, { "FREEDV", "FREEDV", SPOT_OTHER },
	{ "DIGITALVOICE", "FREEDV", SPOT_OTHER }, { "MFSK", "MFSK", SPOT_OTHER },
};
#define MODE_WORDS ((int)(sizeof(mode_words) / sizeof(mode_words[0])))

static const char *const continent_names[SPOT_CONTINENTS] = {
	"NA", "SA", "EU", "AF", "AS", "OC",
};

struct contact {
	char callsign[SPOT_CALLSIGN_ROOM];
	char mode[SPOT_MODE_ROOM];
	int band;
};

struct contacts {
	struct contact *contact;
	int count;
	int room;
};

static struct spot kept[SPOTS_KEPT];
static int kept_count;
static int next_place;
static struct contacts in_log;
static struct contacts coming;

/* a spot's line */

int spot_band_of(int hz) {
	int i;

	for (i = 0; i < SPOT_BANDS; i++) {
		if (hz >= bands[i].low_hz && hz <= bands[i].high_hz)
			return i;
	}
	return SPOT_NO_BAND;
}

const char *spot_band_name(int band) {
	if (band < 0 || band >= SPOT_BANDS)
		return "";
	return bands[band].name;
}

// 14025.0 with three places is 14025000. strtod() is not used, since it
// goes by the desktop's language, and in many a decimal has a comma
static int read_decimal(const char *text, int places) {
	int64_t value = 0;
	int is_after_point = 0;
	int digits = 0;

	for (; *text != 0; text++) {
		if (*text == '.' && !is_after_point) {
			is_after_point = 1;
			continue;
		}
		if (!isdigit((unsigned char)*text))
			return 0;
		digits++;
		if (is_after_point && places == 0)
			continue;
		value = value * 10 + (*text - '0');
		if (value > HIGHEST_READ_HZ)
			return 0;
		if (is_after_point)
			places--;
	}
	for (; places > 0; places--) {
		value *= 10;
		if (value > HIGHEST_READ_HZ)
			return 0;
	}
	if (digits == 0)
		return 0;
	return (int)value;
}

static int take_callsign(char *to, const char *from) {
	int has_letter = 0;
	int i;

	for (i = 0; from[i] != 0; i++) {
		if (i == SPOT_CALLSIGN_ROOM - 1)
			return 0;
		if (!isalnum((unsigned char)from[i]) && from[i] != '/')
			return 0;
		if (isalpha((unsigned char)from[i]))
			has_letter = 1;
		to[i] = (char)toupper((unsigned char)from[i]);
	}
	to[i] = 0;
	return has_letter && i >= SHORTEST_CALLSIGN;
}

static char *next_word(char **at) {
	char *word;

	while (**at == ' ')
		(*at)++;
	if (**at == 0)
		return NULL;
	word = *at;
	while (**at != 0 && **at != ' ')
		(*at)++;
	if (**at != 0)
		*(*at)++ = 0;
	return word;
}

static int is_time(const char *word) {
	int i;

	for (i = 0; i < TIME_LENGTH - 1; i++) {
		if (!isdigit((unsigned char)word[i]))
			return 0;
	}
	return toupper((unsigned char)word[i]) == 'Z' && (word[i + 1] == 0 || word[i + 1] == ' ')
		&& atoi(word) / 100 < HOURS_A_DAY && atoi(word) % 100 < MINUTES_AN_HOUR;
}

static char *find_time(char *text) {
	char *found = NULL;
	char *at;

	for (at = text; *at != 0; at++) {
		if ((at == text || at[-1] == ' ') && strlen(at) >= TIME_LENGTH && is_time(at))
			found = at;
	}
	return found;
}

static int64_t time_of(const char *word, int64_t now_s) {
	int hours_minutes = atoi(word);
	int64_t at_s = now_s - now_s % SECONDS_A_DAY
		+ hours_minutes / 100 * SECONDS_AN_HOUR + hours_minutes % 100 * SECONDS_A_MINUTE;

	if (at_s > now_s + CLOCK_FAST_AT_MOST_S)
		at_s -= SECONDS_A_DAY;
	// just after midnight, a time of just after it by a slow clock
	else if (at_s < now_s + CLOCK_FAST_AT_MOST_S - SECONDS_A_DAY)
		at_s += SECONDS_A_DAY;
	return at_s;
}

static void set_mode(struct spot *spot, const struct mode_word *found) {
	spot->kind = found->kind;
	snprintf(spot->mode, sizeof(spot->mode), "%s", found->mode);
}

static const struct mode_word *find_mode_word(const char *word) {
	int i;

	for (i = 0; i < MODE_WORDS; i++) {
		if (!strcasecmp(word, mode_words[i].word))
			return &mode_words[i];
	}
	return NULL;
}

static int read_mode(struct spot *spot) {
	const struct mode_word *found;
	char word[SPOT_COMMENT_ROOM];
	const char *at = spot->comment;
	int length;

	while (*at != 0) {
		length = 0;
		while (isalnum((unsigned char)*at)) {
			word[length++] = *at++;
			// FT-8 is FT8
			if (length == 2 && !strncasecmp(word, "FT", 2) && *at == '-')
				at++;
		}
		word[length] = 0;
		found = find_mode_word(word);
		if (found != NULL) {
			set_mode(spot, found);
			return 1;
		}
		if (*at != 0)
			at++;
	}
	return 0;
}

static int is_on_ft8(const struct spot *spot) {
	int dial_hz = bands[spot->band].ft8_hz;

	return spot->hz >= dial_hz && spot->hz <= dial_hz + FT8_WIDTH_HZ;
}

static void guess_mode(struct spot *spot) {
	const struct band *band = &bands[spot->band];

	spot->is_mode_guessed = 1;
	if (is_on_ft8(spot))
		set_mode(spot, find_mode_word(FT8));
	else if (spot->hz < band->cw_below_hz)
		set_mode(spot, find_mode_word(CW));
	else if (spot->hz >= band->phone_from_hz)
		set_mode(spot, find_mode_word(PHONE));
	else
		spot->kind = SPOT_OTHER;
}

static void find_place(const char *callsign, struct spot_place *place) {
	struct country country;
	int i;

	place->continent = SPOT_NOWHERE;
	place->cq_zone = 0;
	if (!countries_find(callsign, &country))
		return;
	place->cq_zone = country.cq_zone;
	for (i = 0; i < SPOT_CONTINENTS; i++) {
		if (!strcmp(country.continent, continent_names[i]))
			place->continent = (enum spot_continent)i;
	}
}

static void copy_what_prints(char *to, int room, const char *from) {
	int n = 0;

	for (; *from != 0 && n < room - 1; from++) {
		if (*from == '\t')
			to[n++] = ' ';
		else if (*from >= ' ' && *from <= '~')
			to[n++] = *from;
	}
	to[n] = 0;
}

static void trim(char *text) {
	int length = (int)strlen(text);

	while (length > 0 && text[length - 1] == ' ')
		text[--length] = 0;
}

static void finish_spot(struct spot *spot, char *comment) {
	trim(comment);
	snprintf(spot->comment, sizeof(spot->comment), "%.*s", SPOT_COMMENT_ROOM - 1, comment);
	if (!read_mode(spot))
		guess_mode(spot);
	find_place(spot->dx, &spot->dx_place);
	find_place(spot->de, &spot->de_place);
}

static int read_stations(struct spot *spot, const char *khz, const char *dx, char *de) {
	memset(spot, 0, sizeof(*spot));
	de[strcspn(de, "-")] = 0;
	spot->hz = read_decimal(khz, KHZ_PLACES);
	spot->band = spot_band_of(spot->hz);
	return spot->band != SPOT_NO_BAND && take_callsign(spot->de, de)
		&& take_callsign(spot->dx, dx);
}

static int is_leap(int year) {
	return (year % 4 == 0 && year % 100 != 0) || year % 400 == 0;
}

// 26-Dec-2026 as the seconds at which it began, or -1. The months are the
// clusters', in English whatever the desktop's language
static int64_t read_date(const char *word) {
	static const char *const months[] = { "Jan", "Feb", "Mar", "Apr", "May", "Jun",
		"Jul", "Aug", "Sep", "Oct", "Nov", "Dec" };
	static const int lengths[] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
	char month[4];
	int64_t days = 0;
	int day;
	int year;
	int end = 0;
	int length;
	int i;

	if (sscanf(word, "%2d-%3[A-Za-z]-%4d%n", &day, month, &year, &end) != 3
			|| word[end] != 0 || year < FIRST_YEAR || year > LAST_YEAR)
		return -1;
	for (i = FIRST_YEAR; i < year; i++)
		days += DAYS_A_YEAR + is_leap(i);
	for (i = 0; i < 12; i++) {
		length = lengths[i];
		if (i == 1)
			length += is_leap(year);
		if (!strcasecmp(month, months[i])) {
			if (day < 1 || day > length)
				return -1;
			return (days + day - 1) * SECONDS_A_DAY;
		}
		days += length;
	}
	return -1;
}

// what is before the frequency, such as a prompt, is passed over
static int read_from_list(char *text, int64_t now_s, struct spot *spot) {
	char *at = text;
	char *khz = NULL;
	char *dx = NULL;
	char *word;
	char *time;
	char *de;
	int64_t day_s = -1;

	while (day_s < 0) {
		word = next_word(&at);
		if (word == NULL)
			return 0;
		day_s = read_date(word);
		if (day_s >= 0)
			break;
		khz = dx;
		dx = word;
	}
	time = next_word(&at);
	de = strrchr(at, '<');
	if (khz == NULL || time == NULL || !is_time(time) || de == NULL)
		return 0;
	*de++ = 0;
	de[strcspn(de, "> ")] = 0;
	if (!read_stations(spot, khz, dx, de))
		return 0;
	spot->at_s = day_s + atoi(time) / 100 * SECONDS_AN_HOUR
		+ atoi(time) % 100 * SECONDS_A_MINUTE;
	if (spot->at_s > now_s + CLOCK_FAST_AT_MOST_S)
		return 0;
	spot->is_from_list = 1;
	while (*at == ' ')
		at++;
	finish_spot(spot, at);
	return 1;
}

int spot_read(const char *line, int64_t now_s, struct spot *spot) {
	char text[LINE_ROOM];
	char *at = text;
	char *de;
	char *khz;
	char *dx;
	char *time;

	copy_what_prints(text, sizeof(text), line);
	while (*at == ' ')
		at++;
	if (strncasecmp(at, SPOT_BEGINS, strlen(SPOT_BEGINS)))
		return read_from_list(at, now_s, spot);
	at += strlen(SPOT_BEGINS);
	while (*at == ' ')
		at++;
	de = at;
	at += strcspn(at, ": ");
	if (*at == 0)
		return 0;
	*at++ = 0;
	khz = next_word(&at);
	if (khz != NULL && !strcmp(khz, ":"))
		khz = next_word(&at);
	dx = next_word(&at);
	if (khz == NULL || dx == NULL || !read_stations(spot, khz, dx, de))
		return 0;

	while (*at == ' ')
		at++;
	spot->at_s = now_s;
	time = find_time(at);
	if (time != NULL) {
		spot->at_s = time_of(time, now_s);
		*time = 0;
	}
	finish_spot(spot, at);
	return 1;
}

int spot_write(const char *dx, const char *khz, const char *comment, char *line, int room,
		const char **why) {
	char callsign[SPOT_CALLSIGN_ROOM];
	char said[SPOT_SENT_COMMENT + 1];
	int hz = read_decimal(khz, KHZ_PLACES);
	int tenths = (hz + HZ_PER_KHZ / 20) / (HZ_PER_KHZ / 10);

	line[0] = 0;
	if (!take_callsign(callsign, dx) || strpbrk(callsign, "0123456789") == NULL) {
		*why = "the callsign of the station is needed";
		return 0;
	}
	if (spot_band_of(hz) == SPOT_NO_BAND) {
		*why = "the frequency is needed in kHz, on one of the radio's bands";
		return 0;
	}
	while (*comment == ' ')
		comment++;
	copy_what_prints(said, sizeof(said), comment);
	snprintf(line, room, "DX %d.%d %s %s", tenths / 10, tenths % 10, callsign, said);
	trim(line);
	return 1;
}

void spot_tune(const struct spot *spot, struct spot_tuning *tuning) {
	const struct band *band = &bands[spot->band];

	tuning->hz = spot->hz;
	tuning->has_the_mode = 1;
	tuning->mode = "USB";
	switch (spot->kind) {
	case SPOT_CW:
		tuning->mode = "CW";
		break;
	case SPOT_PHONE:
		tuning->mode = band->phone;
		break;
	case SPOT_FT8:
		tuning->mode = FT8;
		tuning->hz = spot->hz / HZ_PER_KHZ * HZ_PER_KHZ;
		if (is_on_ft8(spot))
			tuning->hz = band->ft8_hz;
		break;
	default:
		tuning->has_the_mode = 0;
	}
}

/* the spots that are kept, and those that are shown */

static struct spot *spot_at(int back) {
	return &kept[(next_place - 1 - back + 2 * SPOTS_KEPT) % SPOTS_KEPT];
}

static int is_kept(const struct spot *spot) {
	const struct spot *other;
	int i;

	for (i = 0; i < kept_count; i++) {
		other = spot_at(i);
		if (other->hz == spot->hz && other->at_s == spot->at_s
				&& !strcmp(other->dx, spot->dx) && !strcmp(other->de, spot->de))
			return 1;
	}
	return 0;
}

// those of a list come the newest first, so of two at the same minute the
// one that comes later goes under
static void put_by_time(void) {
	struct spot moved;
	int i;

	for (i = 0; i + 1 < kept_count && spot_at(i + 1)->at_s >= spot_at(i)->at_s; i++) {
		moved = *spot_at(i);
		*spot_at(i) = *spot_at(i + 1);
		*spot_at(i + 1) = moved;
	}
}

int spots_add(const struct spot *spot) {
	if (is_kept(spot))
		return 0;
	if (spot->is_from_list && kept_count == SPOTS_KEPT
			&& spot->at_s <= spot_at(kept_count - 1)->at_s)
		return 0;
	kept[next_place] = *spot;
	next_place = (next_place + 1) % SPOTS_KEPT;
	if (kept_count < SPOTS_KEPT)
		kept_count++;
	if (spot->is_from_list)
		put_by_time();
	return 1;
}

void spots_forget(void) {
	kept_count = 0;
	next_place = 0;
}

void spots_filter_none(struct spot_filter *filter) {
	filter->bands = SPOT_ALL_BANDS;
	filter->kinds = SPOT_ALL_KINDS;
	filter->dx_continents = SPOT_ALL_CONTINENTS;
	filter->de_continents = SPOT_ALL_CONTINENTS;
	filter->de_zones = SPOT_ALL_ZONES;
	filter->is_logged_hidden = 0;
	filter->oldest_s = SPOT_ANY_AGE;
}

static int is_place_wanted(const struct spot_place *place, unsigned continents,
		uint64_t zones) {
	if (!countries_are_loaded())
		return 1;
	if (continents != SPOT_ALL_CONTINENTS && (place->continent == SPOT_NOWHERE
			|| !(continents & SPOT_BIT(place->continent))))
		return 0;
	return zones == SPOT_ALL_ZONES || (zones & SPOT_ZONE_BIT(place->cq_zone)) != 0;
}

static int is_wanted(const struct spot *spot, const struct spot_filter *filter, int64_t now_s) {
	if (!(filter->bands & SPOT_BIT(spot->band)) || !(filter->kinds & SPOT_BIT(spot->kind)))
		return 0;
	if (filter->oldest_s != SPOT_ANY_AGE && now_s - spot->at_s > filter->oldest_s)
		return 0;
	if (!is_place_wanted(&spot->dx_place, filter->dx_continents, SPOT_ALL_ZONES)
			|| !is_place_wanted(&spot->de_place, filter->de_continents, filter->de_zones))
		return 0;
	return !filter->is_logged_hidden || spots_log_has(spot) != SPOT_LOGGED_HERE;
}

// the newest first
int spots_shown(const struct spot_filter *filter, int64_t now_s,
		const struct spot **shown, int room) {
	const struct spot *spot;
	int count = 0;
	int i;

	for (i = 0; i < kept_count && count < room; i++) {
		spot = spot_at(i);
		if (is_wanted(spot, filter, now_s))
			shown[count++] = spot;
	}
	return count;
}

/* the station's log */

static void forget_contacts(struct contacts *contacts) {
	free(contacts->contact);
	memset(contacts, 0, sizeof(*contacts));
}

static int compare_callsigns(const void *a, const void *b) {
	return strcmp(((const struct contact *)a)->callsign, ((const struct contact *)b)->callsign);
}

// a field of an ADIF record, <CALL:5>VU2XZ, whose name may be in small
// letters and may have its kind after its length, <CALL:5:S>
static void read_field(const char *record, const char *name, char *value, int room) {
	const char *at = record;
	int name_length = (int)strlen(name);
	char *end;
	long length;

	value[0] = 0;
	while ((at = strchr(at, '<')) != NULL) {
		at++;
		end = NULL;
		length = 0;
		if (strchr(at, ':') != NULL)
			length = strtol(strchr(at, ':') + 1, &end, 10);
		if (end == NULL || (*end != '>' && *end != ':'))
			continue;
		end = strchr(end, '>');
		if (end == NULL || length < 0 || length > (long)strlen(end + 1))
			return;
		if (!strncasecmp(at, name, name_length) && at[name_length] == ':') {
			if (length < room)
				snprintf(value, room, "%.*s", (int)length, end + 1);
			return;
		}
		// past the value, which may have a "<" in it
		at = end + 1 + length;
	}
}

static void drop_portable(char *callsign) {
	char *slash = strrchr(callsign, '/');

	if (slash != NULL && (!strcmp(slash, "/P") || !strcmp(slash, "/M")
			|| !strcmp(slash, "/QRP")))
		*slash = 0;
}

static int read_contact(const char *record, struct contact *contact) {
	const struct mode_word *found;
	char value[SPOT_COMMENT_ROOM];
	char submode[SPOT_MODE_ROOM];
	int i;

	read_field(record, "CALL", value, sizeof(value));
	if (!take_callsign(contact->callsign, value))
		return 0;
	drop_portable(contact->callsign);

	contact->band = SPOT_NO_BAND;
	read_field(record, "BAND", value, sizeof(value));
	for (i = 0; i < SPOT_BANDS; i++) {
		if (!strcasecmp(value, bands[i].adif_name))
			contact->band = i;
	}
	if (contact->band == SPOT_NO_BAND) {
		read_field(record, "FREQ", value, sizeof(value));
		contact->band = spot_band_of(read_decimal(value, MHZ_PLACES));
	}

	read_field(record, "MODE", contact->mode, sizeof(contact->mode));
	read_field(record, "SUBMODE", submode, sizeof(submode));
	found = find_mode_word(submode);
	if (found == NULL)
		found = find_mode_word(contact->mode);
	if (!strcasecmp(contact->mode, "AM"))
		found = find_mode_word(PHONE);
	if (found != NULL)
		snprintf(contact->mode, sizeof(contact->mode), "%s", found->mode);
	return 1;
}

void spots_log_begin(void) {
	forget_contacts(&coming);
}

void spots_log_take(const char *record) {
	struct contact contact;
	struct contact *bigger;
	int room;

	if (!read_contact(record, &contact))
		return;
	if (coming.count == coming.room) {
		room = coming.room * 2;
		if (room == 0)
			room = LOG_AT_FIRST;
		bigger = realloc(coming.contact, room * sizeof(*bigger));
		if (bigger == NULL)
			return;
		coming.contact = bigger;
		coming.room = room;
	}
	coming.contact[coming.count++] = contact;
}

void spots_log_end(void) {
	if (coming.count > 0)
		qsort(coming.contact, coming.count, sizeof(struct contact), compare_callsigns);
	forget_contacts(&in_log);
	in_log = coming;
	memset(&coming, 0, sizeof(coming));
}

enum spot_logged spots_log_has(const struct spot *spot) {
	struct contact wanted;
	const struct contact *end = in_log.contact + in_log.count;
	const struct contact *at;

	if (in_log.count == 0)
		return SPOT_NOT_LOGGED;
	snprintf(wanted.callsign, sizeof(wanted.callsign), "%s", spot->dx);
	drop_portable(wanted.callsign);
	at = bsearch(&wanted, in_log.contact, in_log.count, sizeof(wanted), compare_callsigns);
	if (at == NULL)
		return SPOT_NOT_LOGGED;
	while (at > in_log.contact && !compare_callsigns(at - 1, &wanted))
		at--;
	for (; at < end && !compare_callsigns(at, &wanted); at++) {
		if (at->band == spot->band && spot->mode[0] != 0 && !strcmp(at->mode, spot->mode))
			return SPOT_LOGGED_HERE;
	}
	return SPOT_LOGGED_ELSEWHERE;
}
