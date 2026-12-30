// SPDX-License-Identifier: GPL-3.0-or-later
//
// carrier.c — the frequency of a steady carrier, measured to a small part of
// a hertz.
//
// It is for checking the radio's crystal against WWV, crystal_check.c, which
// KK4DAS asked for on 28 December 2026. It knows nothing of the radio: it is
// given the sound card's samples and says where among them the carrier is.
//
// TAKING THE SAMPLES
//
// carrier_begin() is told about where the carrier will be. Each sample given
// to carrier_take() is multiplied by a tone of that frequency, which brings
// the carrier near to nothing, and is then filtered and kept at 4000 a
// second. The filter lets through 1000 Hz either side, and has all but
// removed what is further than 2750 Hz, which would otherwise fold over
// onto it. A minute of this is kept. carrier_take() does little and waits for
// nothing, so that the audio thread can call it; it says 1 when it has all it
// wants. carrier_measure() is to be called after that, from another thread.
//
// FINDING THE CARRIER
//
// The strongest line in the average spectrum of the minute, within the search
// asked for, is taken to be the carrier. WWV's is some 12 dB above the
// tones it is modulated with, 500 and 600 Hz away. If another line, more than
// 20 Hz away, comes within 6 dB of the strongest there is no telling which is
// which, and it says UNCLEAR rather than guess. A line less than 12 dB above
// the noise is called WEAK.
//
// MEASURING IT
//
// The carrier is filtered again, to a few hertz, at ten samples a second, and
// how far it turns from each sample to the next is its frequency. The turns
// are added as vectors, so that a moment when the signal has faded, and its
// phase means nothing, counts for next to nothing. The filter pulls the
// answer toward its own middle when there is noise, so it is moved to the
// answer and the measure taken again, until the two agree.
//
// The minute is also measured in six parts, and how they are spread about the
// whole, each counted by its strength, says how steady the carrier was. The
// ionosphere moves WWV by some tenths of a hertz; a generator that is still
// warming up, or a signal that is not a carrier, moves more and is called
// UNSTEADY.
//
// Samples near the most the sound card can give are called TOO STRONG: the
// receiver is overloaded, and a line in its spectrum may be of its own making.

#include <complex.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "audio.h"
#include "carrier.h"
#include "kiss_fft.h"

#define KEPT_RATE_HZ 4000
#define SAMPLES_TO_ONE (AUDIO_RATE_HZ / KEPT_RATE_HZ)
#define KEPT_MAX (CARRIER_SECONDS * KEPT_RATE_HZ)
#define FILTER_TAPS 240
#define FILTER_EDGE_HZ 1900.0

#define SEGMENT 8192
#define HZ_PER_BIN ((double)KEPT_RATE_HZ / SEGMENT)
#define ANOTHER_LINE_HZ 20.0
#define ANOTHER_WITHIN_DB 6.0
#define LEAST_STRENGTH_DB 12.0
#define DB_PER_BEL 10.0
#define LEAST_POWER 1e-9

#define NARROW_TAPS 800
#define NARROW_HOP 400
#define NARROW_COUNT ((KEPT_MAX - NARROW_TAPS) / NARROW_HOP + 1)
#define NARROW_RATE_HZ ((double)KEPT_RATE_HZ / NARROW_HOP)
#define PARTS 6
#define TIMES_CENTRED 8
#define CENTRED_WITHIN_HZ 0.0005

#define OVERLOAD_AT 2040109465 // 95 in 100 of the largest sample

static double about;
static double complex oscillator;
static double complex oscillator_step;
static float filter_taps[FILTER_TAPS];
static float complex waiting[FILTER_TAPS];
static int waiting_at;
static int until_kept;
static float complex kept[KEPT_MAX];
static int kept_count;
static int is_overloaded;

static double power[SEGMENT];
static double sorted[SEGMENT];
static kiss_fft_cpx fft_from[SEGMENT];
static kiss_fft_cpx fft_to[SEGMENT];
static double complex narrow[NARROW_COUNT];

static double blackman(int i, int taps) {
	double turn = 2 * M_PI * (i + 0.5) / taps;

	return 0.42 - 0.5 * cos(turn) + 0.08 * cos(2 * turn);
}

static double hann(int i, int taps) {
	return 0.5 - 0.5 * cos(2 * M_PI * (i + 0.5) / taps);
}

static void make_the_filter(void) {
	double edge = FILTER_EDGE_HZ / AUDIO_RATE_HZ;
	double sum = 0;
	double x;
	int i;

	for (i = 0; i < FILTER_TAPS; i++) {
		x = i - (FILTER_TAPS - 1) / 2.0;
		filter_taps[i] = sin(2 * M_PI * edge * x) / (M_PI * x) * blackman(i, FILTER_TAPS);
		sum += filter_taps[i];
	}
	for (i = 0; i < FILTER_TAPS; i++)
		filter_taps[i] /= sum;
}

void carrier_begin(double about_hz) {
	about = about_hz;
	oscillator = 1;
	oscillator_step = cexp(-I * 2 * M_PI * about_hz / AUDIO_RATE_HZ);
	make_the_filter();
	memset(waiting, 0, sizeof(waiting));
	waiting_at = 0;
	// the first one is kept once the filter is full
	until_kept = FILTER_TAPS;
	kept_count = 0;
	is_overloaded = 0;
}

static float complex filtered(void) {
	float complex sum = 0;
	int at = waiting_at;
	int i;

	for (i = 0; i < FILTER_TAPS; i++) {
		sum += filter_taps[i] * waiting[at];
		at++;
		if (at == FILTER_TAPS)
			at = 0;
	}
	return sum;
}

int carrier_take(const int32_t *samples, int count) {
	int i;

	for (i = 0; i < count && kept_count < KEPT_MAX; i++) {
		if (samples[i] > OVERLOAD_AT || samples[i] < -OVERLOAD_AT)
			is_overloaded = 1;
		waiting[waiting_at] = samples[i] * oscillator;
		waiting_at++;
		if (waiting_at == FILTER_TAPS)
			waiting_at = 0;
		oscillator *= oscillator_step;
		until_kept--;
		if (until_kept == 0) {
			until_kept = SAMPLES_TO_ONE;
			kept[kept_count] = filtered();
			kept_count++;
		}
	}
	// the products are a little off a length of one, and it would add up
	oscillator /= cabs(oscillator);
	return kept_count == KEPT_MAX;
}

int carrier_seconds_taken(void) {
	return kept_count / KEPT_RATE_HZ;
}

static int measure_the_spectrum(void) {
	kiss_fft_cfg plan = kiss_fft_alloc(SEGMENT, 0, NULL, NULL);
	double window;
	int start;
	int i;

	if (plan == NULL)
		return -1;
	memset(power, 0, sizeof(power));
	for (start = 0; start + SEGMENT <= KEPT_MAX; start += SEGMENT / 2) {
		for (i = 0; i < SEGMENT; i++) {
			window = hann(i, SEGMENT);
			fft_from[i].r = crealf(kept[start + i]) * window;
			fft_from[i].i = cimagf(kept[start + i]) * window;
		}
		kiss_fft(plan, fft_from, fft_to);
		for (i = 0; i < SEGMENT; i++)
			power[i] += (double)fft_to[i].r * fft_to[i].r
				+ (double)fft_to[i].i * fft_to[i].i;
	}
	free(plan);
	return 0;
}

static double power_at(int bin) {
	return power[(bin + SEGMENT) % SEGMENT];
}

static int strongest_bin(int most_bins, int other_than, int apart) {
	double strongest = -1;
	int found = 0;
	int bin;

	for (bin = -most_bins; bin <= most_bins; bin++) {
		if (abs(bin - other_than) < apart)
			continue;
		if (power_at(bin) > strongest) {
			strongest = power_at(bin);
			found = bin;
		}
	}
	return found;
}

static int smaller_first(const void *a, const void *b) {
	double x = *(const double *)a;
	double y = *(const double *)b;

	return (x > y) - (x < y);
}

static double noise_within(int most_bins) {
	int count = 0;
	int bin;

	for (bin = -most_bins; bin <= most_bins; bin++) {
		sorted[count] = power_at(bin);
		count++;
	}
	qsort(sorted, count, sizeof(sorted[0]), smaller_first);
	return sorted[count / 2];
}

static double db_between(double strong, double weak) {
	return DB_PER_BEL * log10((strong + LEAST_POWER) / (weak + LEAST_POWER));
}

static void filter_narrowly(double centre_hz) {
	double complex step = cexp(-I * 2 * M_PI * centre_hz / KEPT_RATE_HZ);
	double complex turn;
	double complex sum;
	int n;
	int i;

	for (n = 0; n < NARROW_COUNT; n++) {
		turn = cexp(-I * 2 * M_PI * fmod(centre_hz * n / NARROW_RATE_HZ, 1.0));
		sum = 0;
		for (i = 0; i < NARROW_TAPS; i++) {
			sum += kept[n * NARROW_HOP + i] * hann(i, NARROW_TAPS) * turn;
			turn *= step;
		}
		narrow[n] = sum;
	}
}

static double complex turns_between(int first, int last) {
	double complex sum = 0;
	int n;

	for (n = first; n < last; n++)
		sum += narrow[n + 1] * conj(narrow[n]);
	return sum;
}

static double hz_of_turns(double complex turns) {
	return carg(turns) * NARROW_RATE_HZ / (2 * M_PI);
}

static double spread_of_parts(double whole_hz) {
	double complex turns;
	double weights = 0;
	double squares = 0;
	double away;
	int part;

	for (part = 0; part < PARTS; part++) {
		turns = turns_between(part * (NARROW_COUNT - 1) / PARTS,
			(part + 1) * (NARROW_COUNT - 1) / PARTS);
		away = hz_of_turns(turns) - whole_hz;
		weights += cabs(turns);
		squares += cabs(turns) * away * away;
	}
	if (weights <= 0)
		return 0;
	return sqrt(squares / weights);
}

int carrier_measure(double search_hz, double steady_within_hz, struct carrier_result *result) {
	int most_bins;
	int bin;
	int another;
	double centre_hz;
	double off_hz = 0;
	int i;

	memset(result, 0, sizeof(*result));
	if (kept_count < KEPT_MAX || search_hz <= 0 || search_hz > CARRIER_SEARCH_MAX_HZ)
		return -1;
	if (measure_the_spectrum() < 0)
		return -1;
	most_bins = (int)(search_hz / HZ_PER_BIN);
	bin = strongest_bin(most_bins, 0, 0);
	another = strongest_bin(most_bins, bin, (int)(ANOTHER_LINE_HZ / HZ_PER_BIN));
	result->strength_db = db_between(power_at(bin), noise_within(most_bins));

	centre_hz = bin * HZ_PER_BIN;
	for (i = 0; i < TIMES_CENTRED; i++) {
		filter_narrowly(centre_hz);
		off_hz = hz_of_turns(turns_between(0, NARROW_COUNT - 1));
		if (fabs(off_hz) < CENTRED_WITHIN_HZ)
			break;
		centre_hz += off_hz;
	}
	result->hz = about + centre_hz;
	result->spread_hz = spread_of_parts(off_hz);

	result->finding = CARRIER_GOOD;
	if (result->spread_hz > steady_within_hz)
		result->finding = CARRIER_UNSTEADY;
	if (db_between(power_at(bin), power_at(another)) < ANOTHER_WITHIN_DB)
		result->finding = CARRIER_UNCLEAR;
	if (result->strength_db < LEAST_STRENGTH_DB)
		result->finding = CARRIER_WEAK;
	if (is_overloaded)
		result->finding = CARRIER_TOO_STRONG;
	return 0;
}
