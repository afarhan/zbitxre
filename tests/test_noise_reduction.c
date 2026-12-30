// SPDX-License-Identifier: GPL-3.0-or-later
//
// test_noise_reduction.c — what dsp/noise_reduction.c does to hiss, to a voice
// and to CW.
//
// It needs no radio. The voice is FreeDV's, tests/rade_speech.wav, and the hiss
// is made here, both within the receiver's passband. What comes out is three
// blocks late, and is compared with what went in three blocks before.
//
// To hear it on a recording of one's own, as RECORD keeps them:
//
//     build/test_noise_reduction recording.wav out.wav 6
//
// writes it with the amount at 6. The file does not say what the AGC's gain
// was, so there the noise reduction has to follow the AGC by itself; in the
// radio it is told.

#include <complex.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "sdr.h"
#include "noise_reduction.h"
#include "wav_file.h"

#define BLOCK (MAX_BINS / 2)
#define RATE_HZ 96000
#define FILE_RATE_HZ 16000
#define UP (RATE_HZ / FILE_RATE_HZ)
#define SPEECH_FILE "tests/rade_speech.wav"
#define SAMPLES (RATE_HZ * 10 / BLOCK * BLOCK)
#define FILE_SAMPLES_MOST (RATE_HZ * 90)
#define LATE (3 * BLOCK)
#define SETTLED (RATE_HZ * 2)
#define LOUD 2.0e7
#define GAIN 2.0e6
#define BLOCK_MS (1000.0 * BLOCK / RATE_HZ)
#define DIT (RATE_HZ * 6 / 100)
#define CW_HZ 700.0

static int checks_failed;
static double voice[SAMPLES];
static double hiss[SAMPLES];
static double mixed[SAMPLES];
static int32_t out[FILE_SAMPLES_MOST];
static kiss_fft_cfg forward;
static kiss_fft_cfg backward;

static void expect(int ok, const char *what) {
	if (ok) {
		printf("  ok      %s\n", what);
		return;
	}
	printf("  FAILED  %s\n", what);
	checks_failed++;
}

static double db(double power_ratio) {
	return 10 * log10(power_ratio + 1e-20);
}

static double power(const double *samples, int from, int to) {
	double sum = 0;
	int i;

	for (i = from; i < to; i++)
		sum += samples[i] * samples[i];
	return sum / (to - from);
}

static void filter_to(double low_hz, double high_hz, double *samples, int count) {
	static complex float before[BLOCK];
	static complex float block[MAX_BINS];
	static complex float bins[MAX_BINS];
	struct filter *f = filter_new(BLOCK, BLOCK + 1);
	int at;
	int i;

	filter_tune(f, low_hz / RATE_HZ, high_hz / RATE_HZ, 5);
	memset(before, 0, sizeof(before));
	for (at = 0; at + BLOCK <= count; at += BLOCK) {
		memcpy(block, before, sizeof(before));
		for (i = 0; i < BLOCK; i++) {
			before[i] = samples[at + i];
			block[BLOCK + i] = samples[at + i];
		}
		kiss_fft(forward, (const kiss_fft_cpx *)block, (kiss_fft_cpx *)bins);
		for (i = 0; i < MAX_BINS; i++)
			bins[i] *= f->fir_coeff[i] / MAX_BINS;
		kiss_fft(backward, (const kiss_fft_cpx *)bins, (kiss_fft_cpx *)block);
		for (i = 0; i < BLOCK; i++)
			samples[at + i] = 2 * crealf(block[BLOCK + i]);
	}
	free(f->fir_coeff);
	free(f);
}

static void scale_to(double *samples, int count, double level) {
	double by = level / sqrt(power(samples, 0, count));
	int i;

	for (i = 0; i < count; i++)
		samples[i] *= by;
}

static int read_voice(void) {
	static int32_t taken[SAMPLES / UP];
	struct wav_file wav;
	int count;
	int i;

	if (wav_open(&wav, SPEECH_FILE) < 0 || wav.rate_hz != FILE_RATE_HZ)
		return -1;
	count = wav_read(&wav, taken, SAMPLES / UP);
	wav_close(&wav);
	if (count <= 0)
		return -1;
	for (i = 0; i < SAMPLES / UP; i++)
		voice[i * UP] = taken[i % count];
	filter_to(300, 3000, voice, SAMPLES);
	scale_to(voice, SAMPLES, LOUD);
	return 0;
}

static void make_hiss(void) {
	int i;
	int k;

	srand(1);
	for (i = 0; i < SAMPLES; i++) {
		hiss[i] = 0;
		for (k = 0; k < 4; k++)
			hiss[i] += (double)rand() / RAND_MAX - 0.5;
	}
	filter_to(300, 3000, hiss, SAMPLES);
	scale_to(hiss, SAMPLES, LOUD);
}

static void mix(const double *wanted, double wanted_db) {
	double by = pow(10, wanted_db / 20);
	int i;

	for (i = 0; i < SAMPLES; i++)
		mixed[i] = hiss[i] + by * wanted[i];
}

static void run(const double *in, int amount) {
	int at;
	int i;

	for (i = 0; i < SAMPLES; i++)
		out[i] = (int32_t)in[i];
	noise_reduction_set(amount);
	noise_reduction_restart();
	for (at = 0; at < SAMPLES; at += BLOCK)
		noise_reduction_block(out + at, GAIN);
}

// how far out[] is the wanted signal and nothing else, as loud as it may be
static double wanted_over_rest(const double *wanted) {
	double with = 0;
	double own = 0;
	double all = 0;
	int i;

	for (i = SETTLED; i < SAMPLES; i++) {
		with += out[i] * wanted[i - LATE];
		own += wanted[i - LATE] * wanted[i - LATE];
		all += (double)out[i] * out[i];
	}
	return db(with * with / own / (all - with * with / own));
}

static double unreduced(const double *wanted) {
	int i;

	for (i = LATE; i < SAMPLES; i++)
		out[i] = (int32_t)mixed[i - LATE];
	return wanted_over_rest(wanted);
}

static double out_power(void) {
	double sum = 0;
	int i;

	for (i = SETTLED; i < SAMPLES; i++)
		sum += (double)out[i] * out[i];
	return sum / (SAMPLES - SETTLED);
}

static void check_off(void) {
	int is_same = 1;
	int i;

	mix(voice, 5);
	run(mixed, 0);
	for (i = 0; i < SAMPLES; i++) {
		if (out[i] != (int32_t)mixed[i])
			is_same = 0;
	}
	expect(is_same, "at 0 not one sample is changed");
}

static void check_hiss(void) {
	static const int amounts[] = { 1, 3, 6, 10 };
	// the most is not reached: hiss flickers, and a little gets through
	static const double least_db[] = { 1.5, 5, 10, 14 };
	unsigned k;

	for (k = 0; k < sizeof(amounts) / sizeof(amounts[0]); k++) {
		double down;
		char what[80];

		run(hiss, amounts[k]);
		down = db(power(hiss, 0, SAMPLES) / out_power());
		snprintf(what, sizeof(what), "at %d hiss alone is %.1f dB down", amounts[k], down);
		expect(down > least_db[k] && down < 2 * amounts[k] + 0.5, what);
	}
}

static void check_voice(void) {
	double before;
	double after;
	char what[100];

	run(voice, 6);
	after = wanted_over_rest(voice);
	snprintf(what, sizeof(what), "a voice with no noise is itself, but for what is %.0f dB under it", after);
	expect(after > 20, what);
	expect(fabs(db(out_power() / power(voice, SETTLED, SAMPLES))) < 0.5, "and as loud");
	mix(voice, 5);
	before = unreduced(voice);
	run(mixed, 6);
	after = wanted_over_rest(voice);
	snprintf(what, sizeof(what), "a voice %.1f dB over the hiss is %.1f over what is left at 6", before, after);
	expect(after > before + 3, what);
}

static void check_cw(void) {
	static double cw[SAMPLES];
	double before;
	double after;
	char what[100];
	int i;

	// a string of dahs, their edges softened by the filter
	for (i = 0; i < SAMPLES; i++) {
		cw[i] = 0;
		if (i / DIT % 4 != 3)
			cw[i] = sin(2 * M_PI * CW_HZ * i / RATE_HZ);
	}
	filter_to(450, 950, cw, SAMPLES);
	scale_to(cw, SAMPLES, LOUD);
	mix(cw, 0);
	before = unreduced(cw);
	run(mixed, 6);
	after = wanted_over_rest(cw);
	snprintf(what, sizeof(what), "CW %.1f dB over the hiss is %.1f over what is left", before, after);
	expect(after > before + 5, what);
}

// the AGC lifts the sound by 20 dB over a second, and drops it at once
static void check_agc(void) {
	static int32_t steady[SAMPLES];
	double gain = 0.1;
	double worst = 0;
	double gain_of[SAMPLES / BLOCK];
	int block;
	int i;

	mix(voice, 5);
	run(mixed, 6);
	memcpy(steady, out, sizeof(steady));
	noise_reduction_restart();
	for (block = 0; block < SAMPLES / BLOCK; block++) {
		gain *= 1.025;
		if (gain > 1)
			gain = 0.1;
		gain_of[block] = gain;
		for (i = 0; i < BLOCK; i++)
			out[block * BLOCK + i] = (int32_t)(mixed[block * BLOCK + i] * gain);
		noise_reduction_block(out + block * BLOCK, GAIN * gain);
	}
	for (i = LATE; i < SAMPLES; i++) {
		double off = fabs(out[i] / gain_of[(i - LATE) / BLOCK] - steady[i]);

		if (off > worst)
			worst = off;
	}
	expect(worst < LOUD * 1e-3, "told of the AGC's gain, it does the same whatever the AGC does");
}

static void check_edges(void) {
	int32_t largest = INT32_MAX;
	int is_sane = 1;
	int i;

	noise_reduction_set(6);
	noise_reduction_restart();
	memset(out, 0, SAMPLES * sizeof(*out));
	for (i = 0; i < 50; i++)
		noise_reduction_block(out + i * BLOCK, 0);
	for (i = 0; i < 50 * BLOCK; i++) {
		if (out[i] != 0)
			is_sane = 0;
	}
	expect(is_sane, "silence, with the AGC's gain at nothing, is silence");
	// after silence, hiss is soon known for hiss
	for (i = 0; i < SAMPLES; i++)
		out[i] = (int32_t)hiss[i];
	for (i = 0; i < SAMPLES; i += BLOCK)
		noise_reduction_block(out + i, GAIN);
	expect(db(power(hiss, 0, SAMPLES) / out_power()) > 9, "and hiss after silence is turned down within 2 seconds");
	for (i = 0; i < 20 * BLOCK; i++) {
		out[i] = largest;
		if (i / 48 % 2)
			out[i] = -largest;
	}
	for (i = 0; i < 20; i++)
		noise_reduction_block(out + i * BLOCK, GAIN);
	is_sane = 1;
	for (i = LATE + BLOCK; i < 20 * BLOCK; i++) {
		int is_down = (i - LATE) / 48 % 2;

		if ((i - LATE) % 48 != 24)
			continue;
		if (is_down != (out[i] < 0))
			is_sane = 0;
	}
	expect(is_sane, "the loudest there can be does not go round");
}

// CW with break-in: the radio sends for a moment, and listens again
static void check_gap(void) {
	double sum = 0;
	int i;

	run(hiss, 6);
	noise_reduction_after_a_gap();
	for (i = 0; i < SAMPLES; i++)
		out[i] = (int32_t)hiss[i];
	for (i = 0; i < 20 * BLOCK; i += BLOCK)
		noise_reduction_block(out + i, GAIN);
	for (i = 7 * BLOCK; i < 20 * BLOCK; i++)
		sum += (double)out[i] * out[i];
	expect(fabs(db(power(hiss, 4 * BLOCK, 17 * BLOCK) / (sum / (13 * BLOCK))) - 11) < 1.5,
		"after a transmission the noise is still known");
}

static void check_time(void) {
	struct timespec from;
	struct timespec to;
	double ms;

	mix(voice, 5);
	clock_gettime(CLOCK_THREAD_CPUTIME_ID, &from);
	run(mixed, 6);
	clock_gettime(CLOCK_THREAD_CPUTIME_ID, &to);
	ms = 1000 * (to.tv_sec - from.tv_sec) + (to.tv_nsec - from.tv_nsec) / 1e6;
	ms /= SAMPLES / BLOCK;
	printf("          a block of %.1f ms takes %.2f ms\n", BLOCK_MS, ms);
	expect(ms < BLOCK_MS / 4, "it is quick enough");
}

static int process_file(const char *from, const char *to, int amount) {
	static double in[FILE_SAMPLES_MOST];
	static int32_t taken[FILE_SAMPLES_MOST / UP];
	struct wav_file wav;
	int count;
	int i;

	if (wav_open(&wav, from) < 0 || wav.rate_hz != FILE_RATE_HZ)
		return -1;
	count = wav_read(&wav, taken, FILE_SAMPLES_MOST / UP);
	wav_close(&wav);
	if (count <= 0)
		return -1;
	for (i = 0; i < count; i++)
		in[i * UP] = (double)UP * taken[i];
	count = count * UP / BLOCK * BLOCK;
	filter_to(0, 5000, in, count);
	for (i = 0; i < count; i++)
		out[i] = (int32_t)in[i];
	noise_reduction_set(amount);
	noise_reduction_restart();
	for (i = 0; i < count; i += BLOCK)
		noise_reduction_block(out + i, GAIN);
	for (i = 0; i < count / UP; i++)
		taken[i] = out[i * UP];
	if (wav_create(&wav, to, FILE_RATE_HZ, 2) < 0)
		return -1;
	wav_write(&wav, taken, count / UP);
	return wav_close(&wav);
}

int main(int argc, char **argv) {
	forward = kiss_fft_alloc(MAX_BINS, 0, NULL, NULL);
	backward = kiss_fft_alloc(MAX_BINS, 1, NULL, NULL);
	if (forward == NULL || backward == NULL || noise_reduction_open() < 0)
		return EXIT_FAILURE;
	if (argc == 4) {
		if (process_file(argv[1], argv[2], atoi(argv[3])) < 0) {
			printf("it could not be read or written\n");
			return EXIT_FAILURE;
		}
		return EXIT_SUCCESS;
	}
	printf("noise reduction:\n");
	if (read_voice() < 0) {
		printf("there is no %s\n", SPEECH_FILE);
		return EXIT_FAILURE;
	}
	make_hiss();
	check_off();
	check_hiss();
	check_voice();
	check_cw();
	check_agc();
	check_edges();
	check_gap();
	check_time();
	if (checks_failed) {
		printf("%d checks failed\n", checks_failed);
		return EXIT_FAILURE;
	}
	printf("all checks passed\n");
	return EXIT_SUCCESS;
}
