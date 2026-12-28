// SPDX-License-Identifier: GPL-3.0-or-later
//
// freedv_calling.c — the frequencies FreeDV's stations call on, by band.
//
// They are those the FreeDV program offers, from its ReportingConfiguration.cpp of
// 26 December 2026, on the bands the radio has: dial frequencies on the upper
// sideband, as RADE2 is on every band. A band with several has them in FreeDV's
// order, but for 80 metres, where 3.800 is first, being the one that every
// class of licence with voice on that band has in the United States. 5.3685,
// which is on none of the channels there, is left out.
//
// RADE1 is on the lower sideband below 10 MHz here, modem_rade.c says why. Its
// dial is 3 kHz higher, which puts the signal in the same place: 7.177, as it was
// before FreeDV went over to the upper.
//
// A band's button goes to its first, and pressed again there, to the next.

#include "freedv_calling.h"

#define EACH_MOST 5
#define LOWER_BELOW_HZ 10000000
#define LOWER_IS_HIGHER_BY_HZ 3000

struct calling {
	const char *band;
	int hz[EACH_MOST];
};

static const struct calling bands[] = {
	{ "80M", { 3800000, 3622000, 3640000, 3690000, 3694000 } },
	{ "60M", { 5403500 } },
	{ "40M", { 7174000, 7194000 } },
	{ "20M", { 14236000, 14240000 } },
	{ "17M", { 18118000 } },
	{ "15M", { 21313000 } },
	{ "12M", { 24933000 } },
	{ "10M", { 28330000, 28720000 } },
};

int freedv_calling_bands(void) {
	return (int)(sizeof(bands) / sizeof(bands[0]));
}

const char *freedv_calling_band(int band) {
	return bands[band].band;
}

static int dial_of(int band, int which, int is_rade1) {
	int hz = bands[band].hz[which];

	if (is_rade1 && hz < LOWER_BELOW_HZ)
		return hz + LOWER_IS_HIGHER_BY_HZ;
	return hz;
}

// which of the band's the dial is on, or -1
static int place_of(int band, int hz, int is_rade1) {
	int i;

	for (i = 0; i < EACH_MOST && bands[band].hz[i] != 0; i++) {
		if (dial_of(band, i, is_rade1) == hz)
			return i;
	}
	return -1;
}

int freedv_calling_is_on(int band, int hz, int is_rade1) {
	return place_of(band, hz, is_rade1) >= 0;
}

int freedv_calling_shown(int band, int hz, int is_rade1) {
	if (freedv_calling_is_on(band, hz, is_rade1))
		return hz;
	return dial_of(band, 0, is_rade1);
}

int freedv_calling_next(int band, int hz, int is_rade1) {
	int next = place_of(band, hz, is_rade1) + 1;

	if (next == EACH_MOST || bands[band].hz[next] == 0)
		next = 0;
	return dial_of(band, next, is_rade1);
}
