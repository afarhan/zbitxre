// SPDX-License-Identifier: GPL-3.0-or-later
//
// carrier.h — the frequency of a steady carrier, measured to a small part of
// a hertz. See carrier.c.

#pragma once

#include <stdint.h>

#define CARRIER_SECONDS 60
#define CARRIER_SEARCH_MAX_HZ 1000.0

enum carrier_finding {
	CARRIER_GOOD,
	CARRIER_WEAK,
	CARRIER_UNCLEAR,
	CARRIER_UNSTEADY,
	CARRIER_TOO_STRONG,
};

struct carrier_result {
	enum carrier_finding finding;
	double hz;
	double strength_db;
	double spread_hz;
};

void carrier_begin(double about_hz);
int carrier_take(const int32_t *samples, int count);
int carrier_seconds_taken(void);
int carrier_measure(double search_hz, double steady_within_hz, struct carrier_result *result);
