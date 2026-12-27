// SPDX-License-Identifier: GPL-3.0-or-later
//
// cluster_settings.c — what the owner has chosen for the DX cluster: the
// host, the filters, and whether the spots are on the screen. They are the
// window's, and not the radio's, and are kept in a file of their own,
// ~/.config/zbitx/cluster.ini:
//
//     [cluster]
//     host=dxc.ve7cc.net:23
//     other=dxc.example.net:7300
//     commands=SET/FT8
//     shown=true
//
//     [filter]
//     bands=20M 40M
//     modes=CW PHONE
//     de_regions=NA
//     de_zones=3 4 5
//     dx_regions=ALL
//     hide_logged=false
//     minutes=30
//
// other is the last host that was typed, kept while another is in use.
// bands and modes may be ALL, or MINE for what the radio is on. No zones is
// all of them. A word that is not known is passed over, and a line with none
// that is known is ALL, so that a slip never leaves the list empty.
//
// Without a file there is no host, so nothing is connected to until one is
// chosen; the spots are those heard in North America, KK4DAS's own region,
// in the last half hour. A file that cannot be read, such as one left all
// zero bytes by a power cut, is the same as none. The file is written beside
// its place, put on the disk and moved in, so that a power cut leaves the
// old one or the new.

#include <glib.h>
#include <string.h>

#include "cluster_settings.h"

#define CLUSTER "cluster"
#define FILTER "filter"
#define ALL "ALL"
#define MINE "MINE"
#define USUAL_MINUTES 30
#define MOST_MINUTES 1440
#define SECONDS_A_MINUTE 60
#define ZONES_ROOM 128
#define ONLY_THE_OWNER 0600

static const char *const kind_names[SPOT_KINDS] = { "CW", "PHONE", "FT8", "OTHER" };
static const char *const continent_names[SPOT_CONTINENTS] = {
	"NA", "SA", "EU", "AF", "AS", "OC",
};

typedef const char *(*name_fn)(int n);

const char *cluster_settings_kind_name(int n) {
	return kind_names[n];
}

const char *cluster_settings_continent_name(int n) {
	return continent_names[n];
}

/* a list of words, and the bits it stands for */

static unsigned read_words(GKeyFile *file, const char *key, name_fn name_of, int count,
		unsigned usual, int *is_mine) {
	char *text = g_key_file_get_string(file, FILTER, key, NULL);
	char **words;
	unsigned bits = 0;
	int i;
	int n;

	if (text == NULL)
		return usual;
	words = g_strsplit_set(text, " ,;", -1);
	for (i = 0; words[i] != NULL; i++) {
		if (is_mine != NULL && !g_ascii_strcasecmp(words[i], MINE))
			*is_mine = 1;
		for (n = 0; n < count; n++) {
			if (!g_ascii_strcasecmp(words[i], name_of(n)))
				bits |= SPOT_BIT(n);
		}
	}
	g_strfreev(words);
	g_free(text);
	if (bits == 0)
		return SPOT_BIT(count) - 1;
	return bits;
}

static void add_words(GString *text, unsigned bits, name_fn name_of, int count) {
	int n;

	if (bits == SPOT_BIT(count) - 1) {
		g_string_append(text, ALL);
		return;
	}
	for (n = 0; n < count; n++) {
		if (!(bits & SPOT_BIT(n)))
			continue;
		if (text->len > 0 && text->str[text->len - 1] != ' ')
			g_string_append_c(text, ' ');
		g_string_append(text, name_of(n));
	}
}

static void write_words(GKeyFile *file, const char *key, unsigned bits, name_fn name_of,
		int count, int is_mine) {
	GString *text = g_string_new(NULL);

	if (is_mine)
		g_string_append(text, MINE);
	else
		add_words(text, bits, name_of, count);
	g_key_file_set_string(file, FILTER, key, text->str);
	g_string_free(text, TRUE);
}

// as CQ magazine names them in the list for its Worked All Zones award
static const char *const zone_names[CLUSTER_ZONES] = {
	"Northwestern Zone of North America",
	"Northeastern Zone of North America",
	"Western Zone of North America",
	"Central Zone of North America",
	"Eastern Zone of North America",
	"Southern Zone of North America",
	"Central American Zone",
	"West Indies Zone",
	"Northern Zone of South America",
	"Western Zone of South America",
	"Central Zone of South America",
	"Southwest Zone of South America",
	"Southeast Zone of South America",
	"Western Zone of Europe",
	"Central European Zone",
	"Eastern Zone of Europe",
	"Western Zone of Siberia",
	"Central Siberian Zone",
	"Eastern Siberian Zone",
	"Balkan Zone",
	"Southwestern Zone of Asia",
	"Southern Zone of Asia",
	"Central Zone of Asia",
	"Eastern Zone of Asia",
	"Japanese Zone",
	"Southeastern Zone of Asia",
	"Philippine Zone",
	"Indonesian Zone",
	"Western Zone of Australia",
	"Eastern Zone of Australia",
	"Central Pacific Zone",
	"New Zealand Zone",
	"Northwestern Zone of Africa",
	"Northeastern Zone of Africa",
	"Central Zone of Africa",
	"Equatorial Zone of Africa",
	"Eastern Zone of Africa",
	"South African Zone",
	"Madagascar Zone",
	"North Atlantic Zone",
};

const char *cluster_settings_zone_name(int zone) {
	if (zone < 1 || zone > CLUSTER_ZONES)
		return "";
	return zone_names[zone - 1];
}

// "3 4 5" or "3,4,5"; what is no zone is passed over
uint64_t cluster_settings_read_zones(const char *text) {
	char **words = g_strsplit_set(text, " ,;", -1);
	uint64_t zones = SPOT_ALL_ZONES;
	gint64 zone;
	int i;

	for (i = 0; words[i] != NULL; i++) {
		zone = g_ascii_strtoll(words[i], NULL, 10);
		if (zone >= 1 && zone <= CLUSTER_ZONES)
			zones |= SPOT_ZONE_BIT(zone);
	}
	g_strfreev(words);
	return zones;
}

void cluster_settings_say_zones(uint64_t zones, char *text, int room) {
	GString *said = g_string_new(NULL);
	int zone;

	for (zone = 1; zone <= CLUSTER_ZONES; zone++) {
		if (!(zones & SPOT_ZONE_BIT(zone)))
			continue;
		if (said->len > 0)
			g_string_append_c(said, ' ');
		g_string_append_printf(said, "%d", zone);
	}
	g_strlcpy(text, said->str, room);
	g_string_free(said, TRUE);
}

static uint64_t read_zones(GKeyFile *file) {
	char *text = g_key_file_get_string(file, FILTER, "de_zones", NULL);
	uint64_t zones;

	if (text == NULL)
		return SPOT_ALL_ZONES;
	zones = cluster_settings_read_zones(text);
	g_free(text);
	return zones;
}

static void write_zones(GKeyFile *file, uint64_t zones) {
	char text[ZONES_ROOM];

	cluster_settings_say_zones(zones, text, sizeof(text));
	g_key_file_set_string(file, FILTER, "de_zones", text);
}

static void read_text(GKeyFile *file, const char *key, char *to, int room) {
	char *text = g_key_file_get_string(file, CLUSTER, key, NULL);

	if (text == NULL)
		return;
	g_strlcpy(to, g_strstrip(text), room);
	g_free(text);
}

void cluster_settings_load(const char *path, struct cluster_settings *settings) {
	GKeyFile *file = g_key_file_new();
	struct spot_filter *filter = &settings->filter;
	int minutes = USUAL_MINUTES;

	memset(settings, 0, sizeof(*settings));
	spots_filter_none(filter);
	filter->de_continents = SPOT_BIT(SPOT_NA);
	if (g_key_file_load_from_file(file, path, G_KEY_FILE_NONE, NULL)) {
		read_text(file, "host", settings->host, sizeof(settings->host));
		read_text(file, "other", settings->other_host, sizeof(settings->other_host));
		read_text(file, "commands", settings->commands, sizeof(settings->commands));
		settings->is_shown = g_key_file_get_boolean(file, CLUSTER, "shown", NULL);
		filter->bands = read_words(file, "bands", spot_band_name, SPOT_BANDS,
			filter->bands, &settings->is_my_band);
		filter->kinds = read_words(file, "modes", cluster_settings_kind_name, SPOT_KINDS,
			filter->kinds, &settings->is_my_kind);
		filter->de_continents = read_words(file, "de_regions", cluster_settings_continent_name,
			SPOT_CONTINENTS, filter->de_continents, NULL);
		filter->dx_continents = read_words(file, "dx_regions", cluster_settings_continent_name,
			SPOT_CONTINENTS, filter->dx_continents, NULL);
		filter->de_zones = read_zones(file);
		filter->is_logged_hidden =
			g_key_file_get_boolean(file, FILTER, "hide_logged", NULL);
		if (g_key_file_has_key(file, FILTER, "minutes", NULL))
			minutes = g_key_file_get_integer(file, FILTER, "minutes", NULL);
	}
	if (minutes < 1 || minutes > MOST_MINUTES)
		minutes = USUAL_MINUTES;
	filter->oldest_s = minutes * SECONDS_A_MINUTE;
	g_key_file_free(file);
}

int cluster_settings_save(const char *path, const struct cluster_settings *settings) {
	const struct spot_filter *filter = &settings->filter;
	GKeyFile *file = g_key_file_new();
	char *folder = g_path_get_dirname(path);
	char *text;
	gsize length;
	int is_saved;

	g_key_file_set_string(file, CLUSTER, "host", settings->host);
	g_key_file_set_string(file, CLUSTER, "other", settings->other_host);
	g_key_file_set_string(file, CLUSTER, "commands", settings->commands);
	g_key_file_set_boolean(file, CLUSTER, "shown", settings->is_shown);
	write_words(file, "bands", filter->bands, spot_band_name, SPOT_BANDS,
		settings->is_my_band);
	write_words(file, "modes", filter->kinds, cluster_settings_kind_name, SPOT_KINDS,
		settings->is_my_kind);
	write_words(file, "de_regions", filter->de_continents, cluster_settings_continent_name,
		SPOT_CONTINENTS, 0);
	write_zones(file, filter->de_zones);
	write_words(file, "dx_regions", filter->dx_continents, cluster_settings_continent_name,
		SPOT_CONTINENTS, 0);
	g_key_file_set_boolean(file, FILTER, "hide_logged", filter->is_logged_hidden);
	g_key_file_set_integer(file, FILTER, "minutes", filter->oldest_s / SECONDS_A_MINUTE);

	text = g_key_file_to_data(file, &length, NULL);
	g_mkdir_with_parents(folder, 0700);
	is_saved = g_file_set_contents_full(path, text, (gssize)length,
		G_FILE_SET_CONTENTS_CONSISTENT, ONLY_THE_OWNER, NULL);
	g_free(text);
	g_free(folder);
	g_key_file_free(file);
	return is_saved;
}

static enum spot_kind kind_of(const char *mode) {
	if (!strcmp(mode, "USB") || !strcmp(mode, "LSB") || !strcmp(mode, "AM"))
		return SPOT_PHONE;
	if (!strcmp(mode, "CW") || !strcmp(mode, "CWR"))
		return SPOT_CW;
	if (!strcmp(mode, "FT8"))
		return SPOT_FT8;
	return SPOT_OTHER;
}

// the filter to put to the spots, with the radio on this band and mode. Off
// every band, MINE is all of them
void cluster_settings_filter(const struct cluster_settings *settings, const char *band,
		const char *mode, struct spot_filter *filter) {
	int i;

	*filter = settings->filter;
	if (settings->is_my_band) {
		filter->bands = SPOT_ALL_BANDS;
		for (i = 0; i < SPOT_BANDS; i++) {
			if (!strcmp(band, spot_band_name(i)))
				filter->bands = SPOT_BIT(i);
		}
	}
	if (settings->is_my_kind)
		filter->kinds = SPOT_BIT(kind_of(mode));
}

// the band and the mode of a filter in a few words: "20M CW", or "ALL"
void cluster_settings_say(const struct spot_filter *filter, char *text, int room) {
	GString *said = g_string_new(NULL);

	if (filter->bands != SPOT_ALL_BANDS)
		add_words(said, filter->bands, spot_band_name, SPOT_BANDS);
	if (filter->kinds != SPOT_ALL_KINDS) {
		if (said->len > 0)
			g_string_append_c(said, ' ');
		add_words(said, filter->kinds, cluster_settings_kind_name, SPOT_KINDS);
	}
	if (said->len == 0)
		g_string_append(said, ALL);
	g_strlcpy(text, said->str, room);
	g_string_free(said, TRUE);
}
