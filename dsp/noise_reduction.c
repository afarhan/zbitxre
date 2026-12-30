// SPDX-License-Identifier: GPL-3.0-or-later
//
// noise_reduction.c — steady noise turned down under a voice or CW.
//
// Asked for by KK4DAS on 29 December 2026. Their noise, in sixteen recordings
// made that day on 20 and 40 metres, is hiss, and it is worst when a station
// stops: the AGC then brings the hiss up, by 9 to 14 dB in three of them.
//
// This is for listening. It makes a voice less tiring to hear, and hardly any
// easier to understand, and it is of no use to a decoder.
//
// WHAT IS DONE
//
// The sound is taken in stretches of 43 ms, one beginning every 10.7 ms, and
// each is turned into bins 23 Hz apart. In every bin the noise is followed as
// it goes along, the bin is turned down by as much as it is likely to be noise
// and not signal, and the bins are turned back into sound. The stretches are
// faded in and out so that they add up to what came in.
//
//   How strong the noise is comes from T. Gerkmann and R. Hendriks, "Unbiased
//   MMSE-based noise power estimation with low complexity and low tracking
//   delay", IEEE Transactions on Audio, Speech and Language Processing, 2012:
//   the likelier it is that a bin has a signal in it, the less the bin is
//   allowed to move what is thought of the noise.
//
//   That alone can take CW for noise: turned on in the middle of a string of
//   dahs it did, and the gaps were too short to put it right. So the noise is
//   also never thought to be much over the quietest the bin has lately been.
//
//   How far a bin is turned down comes from Y. Ephraim and D. Malah, "Speech
//   enhancement using a minimum mean-square error log-spectral amplitude
//   estimator", IEEE Transactions on Acoustics, Speech and Signal Processing,
//   1985. Its estimate of the signal leans on the stretch before, and that is
//   what keeps the noise that is left a hiss, and not a warble.
//
// A steady carrier is noise by this reckoning, and is turned down too.
//
// THE AMOUNT
//
// One number, 0 to 10. At 0 the samples are not touched at all. At any other,
// n, no bin is turned down by more than 2n dB. Hiss flickers, and so goes down
// by a little less than that: 11 dB at 6, and 15 at 10. KK4DAS chose 6 by ear. Some of the hiss is best left: all of it gone sounds broken.
//
// THE AGC
//
// The sound comes after the AGC, whose gain changes from block to block. If
// nothing were done, hiss brought up by the AGC would look like a signal
// beginning. So each block comes with the gain it was given. The gain is taken
// off, the noise is judged as the receiver heard it, and the same gain is put
// back on the same samples. The AGC itself never hears of the noise reduction:
// put before the AGC, it would only have the AGC bring the noise up again.
//
// WHAT IT WAS CHOSEN OVER
//
// Measured on made-up voice and noise, on this radio's Pi: sbitx v5.4's DSP
// took 3 to 5 dB off the hiss and left it warbling, and its ANR took 1 dB. An
// adaptive filter, the older radios' noise reduction, made the voice harder to
// understand. RNNoise, a neural network, took half of the processor's time for
// each block, and turned weak voices down with the noise.
//
// WHO CALLS IT
//
// noise_reduction_open() once, before the sound starts. The amount may be set
// by any thread. The rest is the audio thread's: a block is 1024 samples at
// 96000 a second, changed where they are. noise_reduction_restart() forgets
// everything, and noise_reduction_after_a_gap(), for when the radio has
// transmitted, forgets the sound but not the noise: between the words of CW
// there is no time to learn it again. The sound comes out
// three blocks late, 32 ms. Nothing above 5.2 kHz is kept; the receiver's
// passband ends at 5.

#include <complex.h>
#include <math.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>

#include "sdr.h"
#include "noise_reduction.h"

#define BLOCK (MAX_BINS / 2)
#define RATE_HZ 96000.0
#define BLOCKS 4
#define STRETCH (BLOCKS * BLOCK)
#define HIGHEST_HZ 5200.0
#define BINS ((int)(HIGHEST_HZ * STRETCH / RATE_HZ) + 1)
#define DB_A_STEP 2.0f
#define DB_OF_AMPLITUDE 20.0f
#define POWER_LEAST 1e-20f
#define SAMPLE_MOST 2147483000.0f

// the noise is kept under this many times the quietest there has been in the
// last half to one second, taken over a bin and the two on either side. It is
// not smoothed in time: the gaps in CW are hardly longer than a stretch
#define LULL_STRETCHES 47
#define BINS_BESIDE 2
#define OVER_LULL 10.0f
// a signal is looked for that is 15 dB over the noise, as in the paper
#define SOUGHT 31.6f
#define PRESENCE_MOST 0.99f
// how much of what was thought a block ago is kept
#define KEEP_SIGNAL 0.9734f
#define KEEP_NOISE 0.7427f
#define KEEP_PRESENCE 0.8690f
#define SIGNAL_LEAST 0.003f
#define OVER_NOISE_MOST 1000.0f
#define EULER 0.5772156649f
#define SERIES_TERMS 20

struct bin {
	float noise;
	float signal;
	float presence;
	float quietest;
	float quietest_before;
};

static atomic_int amount_wanted;
static kiss_fft_cfg forward;
static kiss_fft_cfg backward;
static float fade[STRETCH];
static float heard[STRETCH];
static float made[STRETCH];
static float gains[BLOCKS];
static struct bin noise_bins[STRETCH / 2];
static int stretches;
static int blocks_heard;

int noise_reduction_open(void) {
	int i;

	forward = kiss_fft_alloc(STRETCH, 0, NULL, NULL);
	backward = kiss_fft_alloc(STRETCH, 1, NULL, NULL);
	if (forward == NULL || backward == NULL)
		return -1;
	for (i = 0; i < STRETCH; i++)
		fade[i] = (float)sin(M_PI * (i + 0.5) / STRETCH);
	noise_reduction_restart();
	return 0;
}

void noise_reduction_set(int wanted) {
	if (wanted < 0)
		wanted = 0;
	if (wanted > NOISE_REDUCTION_MOST)
		wanted = NOISE_REDUCTION_MOST;
	atomic_store(&amount_wanted, wanted);
}

void noise_reduction_after_a_gap(void) {
	memset(heard, 0, sizeof(heard));
	memset(made, 0, sizeof(made));
	memset(gains, 0, sizeof(gains));
	blocks_heard = 0;
}

void noise_reduction_restart(void) {
	noise_reduction_after_a_gap();
	memset(noise_bins, 0, sizeof(noise_bins));
	stretches = 0;
}

static void follow_the_noise(struct bin *b, float power, float around) {
	float likely;

	// a stretch with silence in it says nothing of the noise, but the first
	// ones are all there is to go by
	if (blocks_heard < BLOCKS && stretches >= BLOCKS)
		return;
	if (stretches < BLOCKS) {
		b->noise = power;
		b->quietest = around;
		b->quietest_before = around;
		return;
	}
	likely = 1 / (1 + (1 + SOUGHT) * expf(-power / b->noise * SOUGHT / (1 + SOUGHT)));
	b->presence = KEEP_PRESENCE * b->presence + (1 - KEEP_PRESENCE) * likely;
	// one that has had a signal for long may be noise that has risen
	if (b->presence > PRESENCE_MOST && likely > PRESENCE_MOST)
		likely = PRESENCE_MOST;
	b->noise = KEEP_NOISE * b->noise
		+ (1 - KEEP_NOISE) * (likely * b->noise + (1 - likely) * power);
	if (stretches % LULL_STRETCHES == 0) {
		b->quietest_before = b->quietest;
		b->quietest = around;
	}
	if (around < b->quietest)
		b->quietest = around;
	if (b->noise > OVER_LULL * fminf(b->quietest, b->quietest_before))
		b->noise = OVER_LULL * fminf(b->quietest, b->quietest_before);
}

// the exponential integral E1, by its series or its continued fraction
static float exponential_integral(float x) {
	float sum;
	float term = 1;
	int k;

	if (x < 1) {
		sum = -EULER - logf(x);
		for (k = 1; k < SERIES_TERMS; k++) {
			term *= -x / k;
			sum -= term / k;
		}
		return sum;
	}
	sum = 0;
	for (k = SERIES_TERMS; k > 0; k--)
		sum = k / (1 + k / (x + sum));
	return expf(-x) / (x + sum);
}

static float gain_of(struct bin *b, float power) {
	float over_noise = power / b->noise;
	float fresh;
	float signal;
	float share;
	float gain;

	if (over_noise > OVER_NOISE_MOST)
		over_noise = OVER_NOISE_MOST;
	fresh = over_noise - 1;
	if (fresh < 0)
		fresh = 0;
	signal = KEEP_SIGNAL * b->signal / b->noise + (1 - KEEP_SIGNAL) * fresh;
	if (signal < SIGNAL_LEAST)
		signal = SIGNAL_LEAST;
	share = signal / (1 + signal);
	gain = share * expf(exponential_integral(share * over_noise + 1e-6f) / 2);
	if (gain > 1)
		gain = 1;
	b->signal = gain * gain * power;
	return gain;
}

static float power_around(const float *power, int middle) {
	float sum = 0;
	int count = 0;
	int i;

	for (i = middle - BINS_BESIDE; i <= middle + BINS_BESIDE; i++) {
		if (i < 0 || i >= BINS)
			continue;
		sum += power[i];
		count++;
	}
	return sum / count;
}

static void reduce(float least) {
	static float power[STRETCH / 2];
	static complex float samples[STRETCH];
	static complex float bins[STRETCH];
	int i;

	for (i = 0; i < STRETCH; i++)
		samples[i] = heard[i] * fade[i];
	kiss_fft(forward, (const kiss_fft_cpx *)samples, (kiss_fft_cpx *)bins);
	for (i = 0; i < BINS; i++)
		power[i] = cnrmf(bins[i]) + POWER_LEAST;
	for (i = 0; i < BINS; i++) {
		float gain;

		follow_the_noise(&noise_bins[i], power[i], power_around(power, i));
		gain = gain_of(&noise_bins[i], power[i]);
		if (gain < least)
			gain = least;
		bins[i] *= gain;
	}
	// only the positive frequencies go back, and the real part of what comes
	// is the half of the sound
	bins[0] *= 0.5f;
	memset(bins + BINS, 0, (STRETCH - BINS) * sizeof(*bins));
	kiss_fft(backward, (const kiss_fft_cpx *)bins, (kiss_fft_cpx *)samples);
	// the four stretches over each sample, faded twice, add up to two
	for (i = 0; i < STRETCH; i++)
		made[i] += crealf(samples[i]) * fade[i] / STRETCH;
	if (blocks_heard == BLOCKS || stretches < BLOCKS)
		stretches++;
	if (stretches == BLOCKS + LULL_STRETCHES * 2)
		stretches = BLOCKS + LULL_STRETCHES;
}

void noise_reduction_block(int32_t *samples, double agc_gain) {
	static int was_off = 1;
	int amount = atomic_load(&amount_wanted);
	int i;

	if (amount == 0) {
		was_off = 1;
		return;
	}
	if (was_off)
		noise_reduction_restart();
	was_off = 0;

	memmove(heard, heard + BLOCK, (STRETCH - BLOCK) * sizeof(*heard));
	memmove(made, made + BLOCK, (STRETCH - BLOCK) * sizeof(*made));
	memset(made + STRETCH - BLOCK, 0, BLOCK * sizeof(*made));
	memmove(gains, gains + 1, (BLOCKS - 1) * sizeof(*gains));
	// a block the AGC made silent has nothing to take the gain off
	gains[BLOCKS - 1] = (float)agc_gain;
	if (blocks_heard < BLOCKS)
		blocks_heard++;
	for (i = 0; i < BLOCK; i++) {
		heard[STRETCH - BLOCK + i] = 0;
		if (agc_gain > 0)
			heard[STRETCH - BLOCK + i] = (float)(samples[i] / agc_gain);
	}
	reduce(powf(10, -DB_A_STEP * amount / DB_OF_AMPLITUDE));
	for (i = 0; i < BLOCK; i++) {
		float sample = made[i] * gains[0];

		if (sample > SAMPLE_MOST)
			sample = SAMPLE_MOST;
		if (sample < -SAMPLE_MOST)
			sample = -SAMPLE_MOST;
		samples[i] = (int32_t)sample;
	}
}
