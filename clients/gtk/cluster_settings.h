// SPDX-License-Identifier: GPL-3.0-or-later
//
// cluster_settings.h — what the owner has chosen for the DX cluster. See
// cluster_settings.c.

#pragma once

#include "cluster_link.h"
#include "spots.h"

struct cluster_settings {
	char host[CLUSTER_HOST_ROOM];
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
void cluster_settings_say(const struct spot_filter *filter, char *text, int room);
