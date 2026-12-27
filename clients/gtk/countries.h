// SPDX-License-Identifier: GPL-3.0-or-later
//
// countries.h — the continent and CQ zone a callsign is in. See countries.c.

#pragma once

#define CONTINENT_ROOM 3

struct country {
	char continent[CONTINENT_ROOM];
	int cq_zone;
};

int countries_load(const char *path);
void countries_forget(void);
int countries_are_loaded(void);
int countries_find(const char *callsign, struct country *found);
