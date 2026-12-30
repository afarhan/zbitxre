// SPDX-License-Identifier: GPL-3.0-or-later
//
// noise_blanker.c — clicks taken out of what the receiver is given.
//
// Asked for by KK4DAS on 29 December 2026. Ignition, arcs on a power line and
// the like are clicks far shorter than anything that is sent on purpose. The
// receiver's filter makes each of them long, and the AGC turns the volume down
// for it, so they have to be taken out before both, from the samples as the
// sound card gives them, 48 kHz wide.
//
// HOW A CLICK IS KNOWN
//
// The classic blanker takes any sample that is too loud for a click and cuts a
// hole. A strong station near the frequency sets it off, or hides the clicks
// from it. Here each sample is foretold from the 24 before it. Noise and
// stations that have been there for a while are foretold as well as they can
// be, whatever their strength, and what is left over is even. A click is not
// foretold, and stands out from it: a sample that is off by more than six
// times what is usual is taken for one.
//
//   1. The foretelling is worked out afresh for each block, by Levinson's and
//      Durbin's method, from the block and the one before it. The one before
//      has had its clicks taken out, and in this one whatever is very loud is
//      cut down for the purpose, or the clicks would be learned as well.
//   2. What is usual is the median of what is left over, which the clicks,
//      being few, do not move.
//   3. A strong station that has just begun, a dah or a syllable, is not
//      foretold either, for it was cut down too. So the foretelling is worked
//      out once more with nothing cut down, and a sample has to be off by four
//      times what is usual in that as well. A station foretells itself there.
//      Clicks do not: each is over before it can. Without this a clean CW
//      signal 65 dB over the noise came out with its errors 16 to 20 dB under
//      it; with it they are 28 to 30, and at 50 dB over, with edges of 2 ms or
//      more, next to none. At six times, arcs were let through.
//   4. The samples from 6 before a click to 24 after it are thrown away. The
//      sound card's filter makes a click ring for about so long.
//   5. They are filled with what fits best with the samples on both sides, by
//      the same foretelling: the least sum of squares of what is left over. So
//      a station goes on through the gap, and in a long gap fades to nothing.
//
// The way of finding and filling is that of Janssen, Veldhuis and Vries,
// "Adaptive interpolation of discrete-time signals that can be modeled as
// autoregressive processes", IEEE Transactions on Acoustics, Speech, and
// Signal Processing, April 1986, and of Vaseghi's work on old gramophone
// records. The code was written for this.
//
// A sample that is not in a gap comes out exactly as it went in.
//
// WHAT IT DOES NOT DO
//
// A switching supply is no row of clicks to a receiver, but carriers or a hiss,
// and stays. So does noise that is there for more than half of the time, since
// that is then what is usual.
//
// USING IT
//
// noise_blanker_set() by any thread; the rest is the audio thread's. A block is
// 1024 samples at 96000 a second, changed where they are, and comes out 256
// samples late, 2.7 ms, so that a gap at the end of a block has its other side
// in view. noise_blanker_restart() is for when the radio has transmitted. When
// it is not wanted the samples are not touched and are not late.

#include <math.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>

#include "sdr.h"
#include "noise_blanker.h"

#define BLOCK (MAX_BINS / 2)
#define AHEAD 256
// what a block's clicks are looked for in: the block that goes out now, and
// what there is of the next
#define LOOKED_AT (BLOCK + AHEAD)
#define ORDER 24
#define LEAD 6
#define TAIL 24
#define TOO_FAR_OFF 6.0
#define STILL_OFF 4.0
#define LOUD 4.0
// the median of the sizes of what is spread as noise is, to its rms
#define MEDIAN_TO_RMS 1.4826
#define MEDIAN_STEP 4
// so that the sums can be solved when there is silence, or a lone carrier
#define A_LITTLE_MORE (1 + 1e-7)
#define LEAST_POWER 1e-3
#define FILL_A_LITTLE_MORE (1 + 1e-9)
#define LEAST_PIVOT 1e-30

static atomic_int is_on_wanted;
static int was_on;
// the block that went out last, the one that goes out now, and what is ahead
static double line[BLOCK + LOOKED_AT];
static double *const now = line + BLOCK;
static double foretell[ORDER + 1];
static double left_over[LOOKED_AT];
static double foretell_as_it_is[ORDER + 1];
static char is_click[LOOKED_AT];
// the lower triangle of the sums for a gap: a row for each sample of it, with
// the diagonal first and those to its left after
static double factor[LOOKED_AT][ORDER + 1];
static double fill[LOOKED_AT];

void noise_blanker_set(int is_wanted) {
	atomic_store(&is_on_wanted, is_wanted);
}

void noise_blanker_restart(void) {
	memset(line, 0, sizeof(line));
}

static int compare(const void *a, const void *b) {
	double x = *(const double *)a;
	double y = *(const double *)b;

	return (x > y) - (x < y);
}

// how large these usually are, as an rms, which the few that are very large
// do not change
static double usual_size(const double *of, int count) {
	static double sizes[LOOKED_AT / MEDIAN_STEP];
	int n = 0;
	int i;

	for (i = 0; i < count; i += MEDIAN_STEP)
		sizes[n++] = fabs(of[i]);
	qsort(sizes, n, sizeof(*sizes), compare);
	return MEDIAN_TO_RMS * sizes[n / 2];
}

// works out the 24 weights that foretell a sample from those before it. There is
// a 1 before them for the sample itself, and their signs are turned about, so
// that the sum of all is what is left over
static void learn_to_foretell(double *foretell, const double *heard, int count) {
	double alike[ORDER + 1];
	double before[ORDER + 1];
	double error;
	double k;
	int i;
	int j;

	for (i = 0; i <= ORDER; i++) {
		alike[i] = 0;
		for (j = i; j < count; j++)
			alike[i] += heard[j] * heard[j - i];
	}
	error = alike[0] * A_LITTLE_MORE + LEAST_POWER;
	memset(foretell, 0, (ORDER + 1) * sizeof(*foretell));
	foretell[0] = 1;
	for (i = 1; i <= ORDER; i++) {
		k = 0;
		for (j = 0; j < i; j++)
			k -= foretell[j] * alike[i - j] / error;
		memcpy(before, foretell, sizeof(before));
		for (j = 1; j <= i; j++)
			foretell[j] = before[j] + k * before[i - j];
		error *= 1 - k * k;
	}
}

// the samples that are off by too much are clicks if they were already
static void keep_what_is_off(const double *foretell, double too_far) {
	double most;
	int i;
	int j;

	for (i = 0; i < LOOKED_AT; i++) {
		left_over[i] = 0;
		for (j = 0; j <= ORDER; j++)
			left_over[i] += foretell[j] * now[i - j];
	}
	most = too_far * usual_size(left_over, LOOKED_AT);
	for (i = 0; i < LOOKED_AT; i++) {
		if (most <= 0 || fabs(left_over[i]) <= most)
			is_click[i] = 0;
	}
}

static void find_the_clicks(void) {
	static double cut_down[2 * BLOCK];
	double loud = LOUD * usual_size(now, BLOCK);
	int i;

	memcpy(cut_down, line, sizeof(cut_down));
	for (i = BLOCK; i < 2 * BLOCK; i++)
		cut_down[i] = fmax(-loud, fmin(loud, cut_down[i]));
	learn_to_foretell(foretell, cut_down, 2 * BLOCK);
	learn_to_foretell(foretell_as_it_is, line, BLOCK + LOOKED_AT);
	memset(is_click, 1, sizeof(is_click));
	keep_what_is_off(foretell, TOO_FAR_OFF);
	keep_what_is_off(foretell_as_it_is, STILL_OFF);
}

// the samples of a gap are what is not known in as many sums, each of them of
// the 24 samples either side of one. Cholesky's method solves them, and there
// is nothing further than 24 from the diagonal to work out
static void fill_the_gap(int from, int count) {
	double *gap = now + from;
	double weights[ORDER + 1];
	int first;
	int i;
	int j;
	int k;

	for (i = 0; i <= ORDER; i++) {
		weights[i] = 0;
		for (j = 0; j + i <= ORDER; j++)
			weights[i] += foretell[j] * foretell[j + i];
	}
	for (i = 0; i < count; i++) {
		fill[i] = 0;
		for (k = -ORDER; k <= ORDER; k++) {
			if (i + k < 0 || i + k >= count)
				fill[i] -= weights[abs(k)] * gap[i + k];
		}
	}
	for (i = 0; i < count; i++) {
		first = 0;
		if (i > ORDER)
			first = i - ORDER;
		for (j = first; j < i; j++) {
			factor[i][i - j] = weights[i - j];
			for (k = first; k < j; k++)
				factor[i][i - j] -= factor[i][i - k] * factor[j][j - k];
			factor[i][i - j] /= factor[j][0];
		}
		factor[i][0] = weights[0] * FILL_A_LITTLE_MORE;
		for (k = first; k < i; k++) {
			factor[i][0] -= factor[i][i - k] * factor[i][i - k];
			fill[i] -= factor[i][i - k] * fill[k];
		}
		factor[i][0] = sqrt(fmax(factor[i][0], LEAST_PIVOT));
		fill[i] /= factor[i][0];
	}
	for (i = count - 1; i >= 0; i--) {
		for (k = i + 1; k < count && k <= i + ORDER; k++)
			fill[i] -= factor[k][k - i] * fill[k];
		fill[i] /= factor[i][0];
	}
	memcpy(gap, fill, count * sizeof(*gap));
}

// clicks near one another make one gap. One that begins in what is ahead is
// left for the next block, which sees more of it
static void take_out_the_clicks(void) {
	int from;
	int to;
	int last;
	int i = 0;

	while (i < LOOKED_AT) {
		if (!is_click[i]) {
			i++;
			continue;
		}
		from = i - LEAD;
		if (from < 0)
			from = 0;
		if (from >= BLOCK)
			return;
		last = i;
		while (i < LOOKED_AT && i - last <= LEAD + TAIL) {
			if (is_click[i])
				last = i;
			i++;
		}
		to = last + TAIL + 1;
		if (to > LOOKED_AT - ORDER)
			to = LOOKED_AT - ORDER;
		if (to > from)
			fill_the_gap(from, to - from);
		if (i < to)
			i = to;
	}
}

static int32_t as_a_sample(double value) {
	return (int32_t)lrint(fmax(INT32_MIN, fmin(INT32_MAX, value)));
}

void noise_blanker_block(int32_t *samples) {
	int is_on = atomic_load(&is_on_wanted);
	int i;

	if (is_on && !was_on)
		noise_blanker_restart();
	was_on = is_on;
	if (!is_on)
		return;
	memmove(line, line + BLOCK, LOOKED_AT * sizeof(*line));
	for (i = 0; i < BLOCK; i++)
		now[AHEAD + i] = samples[i];
	find_the_clicks();
	take_out_the_clicks();
	for (i = 0; i < BLOCK; i++)
		samples[i] = as_a_sample(now[i]);
}
