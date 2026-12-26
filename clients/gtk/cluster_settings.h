// SPDX-License-Identifier: GPL-3.0-or-later
//
// cluster_settings.h — what the owner has chosen for the DX cluster. See
// cluster_settings.c.

#pragma once

#include "cluster_link.h"
#include "spots.h"

struct cluster_settings {
	// empty while the cluster is off
	char host[CLUSTER_HOST_ROOM];
	// the last host that was typed, kept while another is in use
	char other_host[CLUSTER_HOST_ROOM];
	char commands[CLUSTER_COMMANDS_ROOM];
	int is_shown;
	// the band and the mode the radio is on, whatever they are, in place
	// of the filter's own
	int is_my_band;
	int is_my_kind;
	struct spot_filter filter;
};

void cluster_settings_load(const char *path, struct cluster_settings *settings);
int cluster_settings_save(const char *path, const struct cluster_settings *settings);
void cluster_settings_filter(const struct cluster_settings *settings, const char *band,
	const char *mode, struct spot_filter *filter);
// CQ's zones, 1 to 40
#define CLUSTER_ZONES 40

const char *cluster_settings_zone_name(int zone);
uint64_t cluster_settings_read_zones(const char *text);
void cluster_settings_say_zones(uint64_t zones, char *text, int room);
const char *cluster_settings_kind_name(int n);
const char *cluster_settings_continent_name(int n);
void cluster_settings_say(const struct spot_filter *filter, char *text, int room);
