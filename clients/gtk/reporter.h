// SPDX-License-Identifier: GPL-3.0-or-later
//
// reporter.h — the station on FreeDV Reporter. See reporter.c.

#pragma once

void reporter_begin(const char *path, void (*tell_changed)(void),
	void (*tell_asked)(const char *said));
void reporter_took(const char *name, const char *value);
void reporter_tuned(int hz);
void reporter_radio_lost(void);
int reporter_is_on(void);
int reporter_is_listed(void);
int reporter_switch(void);
const char *reporter_status(void);
void reporter_end(void);
