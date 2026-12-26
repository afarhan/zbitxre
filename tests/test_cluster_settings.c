// SPDX-License-Identifier: GPL-3.0-or-later
//
// test_cluster_settings.c — clients/gtk/cluster_settings.c: what is chosen
// for the DX cluster with no file, written and read again, with slips in the
// file, and with a file a power cut left all zero bytes; and the filter it
// makes of the band and the mode the radio is on. The file is one of the
// test's own, in a folder of its own.

#include <glib.h>
#include <glib/gstdio.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cluster_settings.h"

#define SAID_ROOM 80
#define ZEROS 200

static int checks_failed;

static void expect(int ok, const char *what) {
	if (ok) {
		printf("  ok      %s\n", what);
		return;
	}
	printf("  FAILED  %s\n", what);
	checks_failed++;
}

static int is_as_without_a_file(const struct cluster_settings *s) {
	return s->host[0] == 0 && !s->is_shown && s->filter.bands == SPOT_ALL_BANDS
		&& s->filter.kinds == SPOT_ALL_KINDS && s->filter.de_continents == SPOT_BIT(SPOT_NA)
		&& s->filter.dx_continents == SPOT_ALL_CONTINENTS
		&& s->filter.de_zones == SPOT_ALL_ZONES && s->filter.oldest_s == 1800;
}

static int says(const struct spot_filter *filter, const char *wanted) {
	char said[SAID_ROOM];

	cluster_settings_say(filter, said, sizeof(said));
	return !strcmp(said, wanted);
}

int main(void) {
	static const char slips[] =
		"[cluster]\nhost= dxc.example.net:7300 \nshown=perhaps\n"
		"[filter]\nbands=21M, 20m;40M\nmodes=SSTV\nde_zones=3,5 99 -4 x\nminutes=0\n";
	char *folder = g_dir_make_tmp("zbitxre_cluster_XXXXXX", NULL);
	char *inside = g_build_filename(folder, "zbitx", NULL);
	char *path = g_build_filename(inside, "cluster.ini", NULL);
	char zeros[ZEROS] = "";
	char zones[32];
	struct cluster_settings s;
	struct cluster_settings again;
	struct spot_filter filter;
	int band_20 = spot_band_of(14100000);
	int band_40 = spot_band_of(7100000);

	printf("cluster settings:\n");
	cluster_settings_load(path, &s);
	expect(is_as_without_a_file(&s), "with no file: no host, North America, half an hour");

	g_strlcpy(s.host, "dxc.example.net:23", sizeof(s.host));
	g_strlcpy(s.other_host, "192.168.1.9:8000", sizeof(s.other_host));
	g_strlcpy(s.commands, "SET/FT8; SET/SKIMMER", sizeof(s.commands));
	s.is_shown = 1;
	s.is_my_kind = 1;
	s.filter.bands = SPOT_BIT(band_20) | SPOT_BIT(band_40);
	s.filter.dx_continents = SPOT_BIT(SPOT_EU) | SPOT_BIT(SPOT_OC);
	s.filter.de_zones = SPOT_ZONE_BIT(5) | SPOT_ZONE_BIT(40);
	s.filter.is_logged_hidden = 1;
	s.filter.oldest_s = 600;
	cluster_settings_say_zones(cluster_settings_read_zones("5, 3 41 x 0 4"), zones, sizeof(zones));
	expect(!strcmp(zones, "3 4 5"), "typed zones are read, and what is no zone passed over");
	expect(!strcmp(cluster_settings_zone_name(1), "Northwestern Zone of North America")
		&& !strcmp(cluster_settings_zone_name(5), "Eastern Zone of North America")
		&& !strcmp(cluster_settings_zone_name(CLUSTER_ZONES), "North Atlantic Zone")
		&& cluster_settings_zone_name(0)[0] == 0
		&& cluster_settings_zone_name(CLUSTER_ZONES + 1)[0] == 0, "the zones have their names");
	expect(cluster_settings_read_zones("") == SPOT_ALL_ZONES, "no zones typed is all of them");
	expect(cluster_settings_save(path, &s), "it is written, and its folder made");
	cluster_settings_load(path, &again);
	expect(!strcmp(again.host, s.host) && !strcmp(again.commands, s.commands)
			&& !strcmp(again.other_host, s.other_host)
			&& again.is_shown && again.is_my_kind && !again.is_my_band
			&& !memcmp(&again.filter, &s.filter, sizeof(filter)),
		"and read again it is the same");

	g_file_set_contents(path, slips, -1, NULL);
	cluster_settings_load(path, &s);
	expect(!strcmp(s.host, "dxc.example.net:7300") && !s.is_shown
			&& s.filter.bands == (SPOT_BIT(band_20) | SPOT_BIT(band_40))
			&& s.filter.kinds == SPOT_ALL_KINDS
			&& s.filter.de_zones == (SPOT_ZONE_BIT(3) | SPOT_ZONE_BIT(5))
			&& s.filter.oldest_s == 1800,
		"what is not known in it is passed over, and no word that is known is all");
	g_file_set_contents(path, zeros, sizeof(zeros), NULL);
	cluster_settings_load(path, &s);
	expect(is_as_without_a_file(&s), "all zero bytes is as no file");

	s.is_my_band = 1;
	s.is_my_kind = 1;
	cluster_settings_filter(&s, "20M", "LSB", &filter);
	expect(filter.bands == SPOT_BIT(band_20) && filter.kinds == SPOT_BIT(SPOT_PHONE)
			&& says(&filter, "20M PHONE"), "MINE is the radio's band and mode");
	cluster_settings_filter(&s, "OUT", "CWR", &filter);
	expect(filter.bands == SPOT_ALL_BANDS && says(&filter, "CW"),
		"and off every band, every band");
	spots_filter_none(&filter);
	expect(says(&filter, "ALL"), "no filter is said to be ALL");

	g_remove(path);
	g_rmdir(inside);
	g_rmdir(folder);
	g_free(path);
	g_free(inside);
	g_free(folder);
	if (checks_failed) {
		printf("cluster settings: %d checks FAILED\n", checks_failed);
		return EXIT_FAILURE;
	}
	printf("cluster settings: all checks passed\n");
	return EXIT_SUCCESS;
}
