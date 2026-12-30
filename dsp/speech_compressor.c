// SPDX-License-Identifier: GPL-3.0-or-later
//
// speech_compressor.c — speech made stronger for SSB, with its peaks held.
//
// Asked for by KK4DAS on 29 December 2026. Speech is mostly quiet: in a clip
// of ordinary speech the average is 15 dB under the highest peak, and it is
// the peaks that the transmitter runs out of room for. Turning MIC up only
// drives them too hard. This brings up what is between the peaks, and holds
// the peaks where they are.
//
// THE LEVEL THE PEAKS ARE HELD AT
//
// It is that of 2TONE's peaks, which is the drive the transmitter is known to
// take cleanly; modem_rade.c puts RADE's there too. The limit does not depend
// on MIC. How much the speech is compressed does, since the thresholds are
// fixed and MIC is what sets the speech against them. There is no automatic
// gain: a leveller was tried before RADE's codec and brought up the noise of
// the pauses, and modem_rade.c says how that sounded.
//
// THE AMOUNT
//
// One number, 0 to 10. At 0 the samples are not touched at all. At any other,
// n, speech more than n dB under the limit is raised by 1.05 n dB; above that
// it is compressed, four to one; and what still goes over the limit is
// clipped: 0.3 n dB of the peaks of speech that just reached it before.
//
// WHAT IS DONE
//
//   1. The speech is filtered as tx_process() will filter it, but to one
//      sideband, so that it is a complex signal whose size is the envelope
//      that will be on the air.
//   2. The compressor turns it down by how strong it has been: within 3 ms
//      when it gets louder, and over 120 ms when it gets quieter.
//   3. The envelope is clipped, and what that puts outside the passband is
//      filtered off. The filter brings some of the peaks back, so both are
//      done twice.
//   4. A limiter that sees 4 ms ahead turns down the little that is left over.
//
// The transmitter's filter then brings the peaks up a little once more, and
// by more the harder the speech was clipped: 0.9 dB was the most seen, with
// speech 16 dB over the limit. So the envelope is held half a dB under it, and
// what goes on the air is over by less than half a dB at the worst.
//
// Clipping the audio itself would not hold the peaks: the envelope of a
// sideband goes higher than its audio does, by any amount for a square wave.
// To clip the envelope, filter it and deal with what comes back is the idea of
// David Hershberger, W9GR, "Controlled Envelope Single Sideband", QEX,
// November 2014. drexjj's sbitx has a processor made on it by KB2ML and
// KD8CGH. None of its code is here: it has an automatic gain before it, which
// this is meant to do without.
//
// THE FILTERS
//
// They are filter.c's, worked by overlap and save as the radio's own are. The
// first is as the transmitter's. Those after the clipping are only to take off
// what the clipping made, and are steeper and a little wider, so that the
// speech is not narrowed again each time; the transmitter's own filter comes
// after them all.
//
// When this was tried in a simulation, a very steep edge at 3000 Hz, 60 Hz
// wide, was heard by KK4DAS as a faint squeal on the peaks of the voice, more
// with more compression. With a gentler edge it was gone, and the radio's is
// gentler still.
//
// Each filter makes the speech 5.3 ms later and the limiter 4 ms, 20 ms in
// all.
//
// WHO CALLS IT
//
// speech_compressor_open() once, before the sound starts. The amount may be
// set by any thread. The rest is the audio thread's: a block is 1024 samples,
// changed where they are, in the units a modem's tx() fills, and
// speech_compressor_restart() forgets the last over before a new one.

#include <complex.h>
#include <math.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>

#include "sdr.h"
#include "speech_compressor.h"

#define BLOCK (MAX_BINS / 2)
#define RATE_HZ 96000.0
#define KAISER_BETA 5
#define SPEECH_LOW_HZ 300.0
#define SPEECH_HIGH_HZ 3000.0
#define AFTER_LOW_HZ 250.0
#define AFTER_HIGH_HZ 3050.0
#define AFTER_BETA 2
// one sideband of a real signal has half of its size
#define ONE_SIDEBAND 2.0f

// 2TONE's two tones, 2^30 each at the peak, over modem_2tone.c's divisor
#define LIMIT ((float)(2 * 1073741824.0 / 50000000000.0))
// half a dB under it, where the envelope is held
#define HELD_AT (0.944f * LIMIT)
#define RATIO 4.0f
#define GAIN_A_STEP_DB 1.05f
#define ATTACK_MS 3.0
#define RELEASE_MS 120.0
#define AMOUNT_MS 20.0
#define POWER_LEAST 1e-20f
#define DB_OF_POWER 10.0f
#define DB_OF_AMPLITUDE 20.0f

// the gains are worked out for every 16 samples, and go evenly from one to
// the next
#define STEP 16
#define STEPS (BLOCK / STEP)
#define STEP_MS (1000.0 * STEP / RATE_HZ)
// how strong the speech is, is judged over 1 ms
#define JUDGED_STEPS 6
#define AHEAD_STEPS 24
#define AHEAD (AHEAD_STEPS * STEP)

struct pass {
	struct filter *filter;
	complex float before[BLOCK];
};

static atomic_int amount_wanted;
static kiss_fft_cfg forward;
static kiss_fft_cfg backward;
static struct pass speech_pass;
static struct pass after_passes[2];
static float attack_share;
static float release_share;
static float amount_share;

static float amount;
static float judged[JUDGED_STEPS];
static int judged_at;
static float turned_down_db;
static float compressor_gain;
static complex float ahead[AHEAD + BLOCK];
static float needed[AHEAD_STEPS + 1];
static float held[AHEAD_STEPS];
static int needed_at;
static int held_at;
static float limiter_gain;

static float share_of(double time_ms) {
	return (float)(1 - exp(-STEP_MS / time_ms));
}

static int pass_open(struct pass *p, double low_hz, double high_hz, float beta) {
	p->filter = filter_new(BLOCK, BLOCK + 1);
	return filter_tune(p->filter, low_hz / RATE_HZ, high_hz / RATE_HZ, beta);
}

int speech_compressor_open(void) {
	forward = kiss_fft_alloc(MAX_BINS, 0, NULL, NULL);
	backward = kiss_fft_alloc(MAX_BINS, 1, NULL, NULL);
	if (forward == NULL || backward == NULL)
		return -1;
	if (pass_open(&speech_pass, SPEECH_LOW_HZ, SPEECH_HIGH_HZ, KAISER_BETA) < 0
			|| pass_open(&after_passes[0], AFTER_LOW_HZ, AFTER_HIGH_HZ, AFTER_BETA) < 0
			|| pass_open(&after_passes[1], AFTER_LOW_HZ, AFTER_HIGH_HZ, AFTER_BETA) < 0)
		return -1;
	attack_share = share_of(ATTACK_MS);
	release_share = share_of(RELEASE_MS);
	amount_share = share_of(AMOUNT_MS);
	speech_compressor_restart();
	return 0;
}

void speech_compressor_set(int wanted) {
	if (wanted < 0)
		wanted = 0;
	if (wanted > SPEECH_COMPRESSOR_MOST)
		wanted = SPEECH_COMPRESSOR_MOST;
	atomic_store(&amount_wanted, wanted);
}

void speech_compressor_restart(void) {
	int i;

	memset(speech_pass.before, 0, sizeof(speech_pass.before));
	memset(after_passes[0].before, 0, sizeof(after_passes[0].before));
	memset(after_passes[1].before, 0, sizeof(after_passes[1].before));
	memset(ahead, 0, sizeof(ahead));
	memset(judged, 0, sizeof(judged));
	judged_at = 0;
	for (i = 0; i <= AHEAD_STEPS; i++)
		needed[i] = 1;
	for (i = 0; i < AHEAD_STEPS; i++)
		held[i] = 1;
	needed_at = 0;
	held_at = 0;
	limiter_gain = 1;
	turned_down_db = 0;
	amount = atomic_load(&amount_wanted);
	compressor_gain = powf(10, GAIN_A_STEP_DB * amount / DB_OF_AMPLITUDE);
}

// the two transforms make a signal as many times larger as they have bins
static void pass_block(struct pass *p, complex float *signal) {
	static complex float samples[MAX_BINS];
	static complex float bins[MAX_BINS];
	int i;

	memcpy(samples, p->before, sizeof(p->before));
	memcpy(samples + BLOCK, signal, sizeof(p->before));
	memcpy(p->before, signal, sizeof(p->before));
	kiss_fft(forward, (const kiss_fft_cpx *)samples, (kiss_fft_cpx *)bins);
	for (i = 0; i < MAX_BINS; i++)
		bins[i] *= p->filter->fir_coeff[i] / MAX_BINS;
	kiss_fft(backward, (const kiss_fft_cpx *)bins, (kiss_fft_cpx *)samples);
	memcpy(signal, samples + BLOCK, sizeof(p->before));
}

static float power_of(complex float sample) {
	return crealf(sample) * crealf(sample) + cimagf(sample) * cimagf(sample);
}

static void apply_gain(complex float *signal, float from, float to) {
	float a_sample = (to - from) / STEP;
	int i;

	for (i = 0; i < STEP; i++)
		signal[i] *= from + a_sample * (i + 1);
}

static float power_lately(const complex float *signal) {
	float sum = 0;
	int i;

	for (i = 0; i < STEP; i++)
		sum += power_of(signal[i]);
	judged[judged_at] = sum / STEP;
	judged_at = (judged_at + 1) % JUDGED_STEPS;
	sum = 0;
	for (i = 0; i < JUDGED_STEPS; i++)
		sum += judged[i];
	return sum / JUDGED_STEPS;
}

static void compress(complex float *signal) {
	int s;

	for (s = 0; s < STEPS; s++) {
		float over_db = DB_OF_POWER * log10f(power_lately(signal + s * STEP)
			/ (LIMIT * LIMIT) + POWER_LEAST);
		float down_db = 0;
		float share = release_share;
		float gain;

		amount += amount_share * (atomic_load(&amount_wanted) - amount);
		over_db += amount;
		if (over_db > 0)
			down_db = over_db * (1 - 1 / RATIO);
		if (down_db > turned_down_db)
			share = attack_share;
		turned_down_db += share * (down_db - turned_down_db);
		gain = powf(10, (GAIN_A_STEP_DB * amount - turned_down_db) / DB_OF_AMPLITUDE);
		apply_gain(signal + s * STEP, compressor_gain, gain);
		compressor_gain = gain;
	}
}

static void clip_envelope(complex float *signal) {
	int i;

	for (i = 0; i < BLOCK; i++) {
		float power = power_of(signal[i]);

		if (power > HELD_AT * HELD_AT)
			signal[i] *= HELD_AT / sqrtf(power);
	}
}

static float gain_needed(const complex float *signal) {
	float most = 0;
	int i;

	for (i = 0; i < STEP; i++) {
		float power = power_of(signal[i]);

		if (power > most)
			most = power;
	}
	if (most <= HELD_AT * HELD_AT)
		return 1;
	return HELD_AT / sqrtf(most);
}

// the least gain that any step from the one going out to the newest needs is
// held, and the last of those are averaged. Every one of them was held with
// the step going out in view, so that step is never given more than it needs
static float gain_ahead(float newest) {
	float least = 1;
	float sum = 0;
	int i;

	needed[needed_at] = newest;
	needed_at = (needed_at + 1) % (AHEAD_STEPS + 1);
	for (i = 0; i <= AHEAD_STEPS; i++) {
		if (needed[i] < least)
			least = needed[i];
	}
	held[held_at] = least;
	held_at = (held_at + 1) % AHEAD_STEPS;
	for (i = 0; i < AHEAD_STEPS; i++)
		sum += held[i];
	return sum / AHEAD_STEPS;
}

static void limit(complex float *signal) {
	int s;

	memcpy(ahead + AHEAD, signal, BLOCK * sizeof(*signal));
	for (s = 0; s < STEPS; s++) {
		float gain = gain_ahead(gain_needed(ahead + AHEAD + s * STEP));

		apply_gain(ahead + s * STEP, limiter_gain, gain);
		limiter_gain = gain;
	}
	memcpy(signal, ahead, BLOCK * sizeof(*signal));
	memmove(ahead, ahead + BLOCK, AHEAD * sizeof(*signal));
}

void speech_compressor_block(double *samples) {
	static complex float signal[BLOCK];
	static int was_off = 1;
	int i;

	if (atomic_load(&amount_wanted) == 0) {
		was_off = 1;
		return;
	}
	if (was_off)
		speech_compressor_restart();
	was_off = 0;
	for (i = 0; i < BLOCK; i++)
		signal[i] = ONE_SIDEBAND * (float)samples[i];
	pass_block(&speech_pass, signal);
	compress(signal);
	for (i = 0; i < 2; i++) {
		clip_envelope(signal);
		pass_block(&after_passes[i], signal);
	}
	limit(signal);
	for (i = 0; i < BLOCK; i++)
		samples[i] = crealf(signal[i]);
}
