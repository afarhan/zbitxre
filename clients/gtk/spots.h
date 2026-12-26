// SPDX-License-Identifier: GPL-3.0-or-later
//
// spots.h — the spots a DX cluster sends: read, chosen among and kept. See
// spots.c.

#pragma once

#include <stdint.h>

#define SPOT_CALLSIGN_ROOM 16
#define SPOT_COMMENT_ROOM 64
#define SPOT_MODE_ROOM 12
#define SPOT_BANDS 9
#define SPOT_NO_BAND (-1)
#define SPOTS_KEPT 500

// a bit for each band, kind of mode and continent, and for each CQ zone
#define SPOT_BIT(n) (1u << (n))
#define SPOT_ZONE_BIT(zone) (1ull << (zone))
#define SPOT_ALL_BANDS (SPOT_BIT(SPOT_BANDS) - 1)
#define SPOT_ALL_KINDS (SPOT_BIT(SPOT_KINDS) - 1)
#define SPOT_ALL_CONTINENTS (SPOT_BIT(SPOT_CONTINENTS) - 1)
#define SPOT_ALL_ZONES 0ull
#define SPOT_ANY_AGE 0
// a line to send, and the longest comment in it: DXSpider shows 30 of it
#define SPOT_LINE_ROOM 80
#define SPOT_SENT_COMMENT 30

enum spot_kind { SPOT_CW, SPOT_PHONE, SPOT_FT8, SPOT_OTHER, SPOT_KINDS };

enum spot_continent { SPOT_NA, SPOT_SA, SPOT_EU, SPOT_AF, SPOT_AS, SPOT_OC, SPOT_CONTINENTS };
#define SPOT_NOWHERE SPOT_CONTINENTS

struct spot_place {
	enum spot_continent continent;
	int cq_zone;
};

struct spot {
	char dx[SPOT_CALLSIGN_ROOM];
	char de[SPOT_CALLSIGN_ROOM];
	char comment[SPOT_COMMENT_ROOM];
	int hz;
	int band;
	enum spot_kind kind;
	// the mode as the logbook would have it, empty if it is not known
	char mode[SPOT_MODE_ROOM];
	int is_mode_guessed;
	struct spot_place dx_place;
	struct spot_place de_place;
	// seconds since 1970, UTC
	int64_t at_s;
	// from a list of what was spotted before, and not as it was spotted
	int is_from_list;
};

struct spot_filter {
	unsigned bands;
	unsigned kinds;
	unsigned dx_continents;
	unsigned de_continents;
	uint64_t de_zones;
	int is_logged_hidden;
	int oldest_s;
};

enum spot_logged { SPOT_NOT_LOGGED, SPOT_LOGGED_ELSEWHERE, SPOT_LOGGED_HERE };

struct spot_tuning {
	int hz;
	const char *mode;
	int has_the_mode;
};

int spot_read(const char *line, int64_t now_s, struct spot *spot);
int spot_write(const char *dx, const char *khz, const char *comment, char *line, int room,
	const char **why);
int spot_band_of(int hz);
const char *spot_band_name(int band);
void spot_tune(const struct spot *spot, struct spot_tuning *tuning);

int spots_add(const struct spot *spot);
void spots_forget(void);
void spots_filter_none(struct spot_filter *filter);
int spots_shown(const struct spot_filter *filter, int64_t now_s,
	const struct spot **shown, int room);

void spots_log_begin(void);
void spots_log_take(const char *record);
void spots_log_end(void);
enum spot_logged spots_log_has(const struct spot *spot);
