// SPDX-License-Identifier: GPL-3.0-or-later
//
// test_speech_compressor.c — what dsp/speech_compressor.c does to speech, and
// what then goes on the air.
//
// It needs no radio. The speech is FreeDV's, tests/rade_speech.wav, set as
// strong as each test wants it. Everything is measured after a filter like
// tx_process()'s, on the envelope, since that is what the transmitter sends.
//
// To hear it on a recording of one's own, at 16000 samples a second:
//
//     build/test_speech_compressor voice_clip.wav out.wav 6
//
// writes what would be sent with the amount at 6, at 16000 samples a second,
// and says how strong it is. The limit is at 85 percent of the file's full
// scale; an amount of 0 can go over it, and is turned down to fit.

#include <complex.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "sdr.h"
#include "speech_compressor.h"
#include "wav_file.h"

#define BLOCK (MAX_BINS / 2)
#define RATE_HZ 96000
#define FILE_RATE_HZ 16000
#define UP (RATE_HZ / FILE_RATE_HZ)
#define SPEECH_FILE "tests/rade_speech.wav"
#define TEST_SECONDS 8
#define SAMPLES_MOST (RATE_HZ * 64)
#define LIMIT (2 * 1073741824.0 / 50000000000.0)
// what a sample of a 24 bit clip is, in the units of a modem's tx()
#define CLIP_SAMPLE (128.0 / 2000000000.0)
#define FILE_FULL 27852.0
#define FRAME 960
#define SPEECH_UNDER_LOUDEST 0.0316
#define PEAK_SLACK_DB 0.5
#define BLOCK_MS (1000.0 * BLOCK / RATE_HZ)
#define SETTLED (RATE_HZ / 2)

struct strength {
	double peak_db;
	double speech_db;
	double outside_db;
};

static int checks_failed;
static double speech[SAMPLES_MOST];
static double sent[SAMPLES_MOST];
static complex float on_air[SAMPLES_MOST];
static struct filter *tx_filter;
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

static double db(double ratio) {
	return 20 * log10(ratio + 1e-12);
}

static void filter_all(const struct filter *f, const double *in, complex float *out, int count) {
	static complex float samples[MAX_BINS];
	static complex float bins[MAX_BINS];
	int at;
	int i;

	for (at = 0; at + BLOCK <= count; at += BLOCK) {
		for (i = 0; i < MAX_BINS; i++) {
			samples[i] = 0;
			if (at + i >= BLOCK)
				samples[i] = in[at + i - BLOCK];
		}
		kiss_fft(forward, (const kiss_fft_cpx *)samples, (kiss_fft_cpx *)bins);
		for (i = 0; i < MAX_BINS; i++)
			bins[i] *= f->fir_coeff[i] / MAX_BINS;
		kiss_fft(backward, (const kiss_fft_cpx *)bins, (kiss_fft_cpx *)samples);
		for (i = 0; i < BLOCK; i++)
			out[at + i] = 2 * samples[BLOCK + i];
	}
}

static int read_speech(const char *path, double *into, double a_sample) {
	static double spread[SAMPLES_MOST];
	static int32_t taken[SAMPLES_MOST / UP];
	struct filter *f = filter_new(BLOCK, BLOCK + 1);
	struct wav_file wav;
	double mean = 0;
	int count;
	int i;

	if (wav_open(&wav, path) < 0 || wav.rate_hz != FILE_RATE_HZ)
		return -1;
	count = wav_read(&wav, taken, SAMPLES_MOST / UP);
	wav_close(&wav);
	for (i = 0; i < count; i++)
		mean += (double)taken[i] / count;
	memset(spread, 0, sizeof(spread));
	for (i = 0; i < count; i++)
		spread[i * UP] = UP * a_sample * (taken[i] - mean);
	filter_tune(f, 0.0, 7000.0 / RATE_HZ, 5);
	filter_all(f, spread, on_air, SAMPLES_MOST);
	count = count * UP / BLOCK * BLOCK;
	for (i = 0; i < count; i++)
		into[i] = crealf(on_air[i]);
	return count;
}

static void compress_all(const double *in, int count, int amount) {
	int at;

	memcpy(sent, in, count * sizeof(double));
	speech_compressor_set(amount);
	speech_compressor_restart();
	for (at = 0; at + BLOCK <= count; at += BLOCK)
		speech_compressor_block(sent + at);
}

static double frame_level(const complex float *signal) {
	double sum = 0;
	int i;

	for (i = 0; i < FRAME; i++)
		sum += creal(signal[i] * conjf(signal[i]));
	return sqrt(sum / FRAME);
}

static double share_outside(int count) {
	static complex float samples[MAX_BINS];
	static complex float bins[MAX_BINS];
	double inside = 0;
	double outside = 0;
	int at;
	int i;

	for (at = 0; at + MAX_BINS <= count; at += BLOCK) {
		for (i = 0; i < MAX_BINS; i++)
			samples[i] = on_air[at + i] * (0.5 - 0.5 * cos(2 * M_PI * i / MAX_BINS));
		kiss_fft(forward, (const kiss_fft_cpx *)samples, (kiss_fft_cpx *)bins);
		for (i = 0; i < MAX_BINS; i++) {
			double hz = i * (double)RATE_HZ / MAX_BINS;
			double power = creal(bins[i] * conjf(bins[i]));

			if (hz < 3600)
				inside += power;
			else
				outside += power;
		}
	}
	return 10 * log10(outside / inside + 1e-12);
}

// how strong what goes on the air is, against the limit
static struct strength measure(int count) {
	struct strength s;
	double loudest = 0;
	double peak = 0;
	double sum = 0;
	int spoken = 0;
	int i;

	filter_all(tx_filter, sent, on_air, count);
	for (i = 0; i < count; i++)
		peak = fmax(peak, cabsf(on_air[i]));
	for (i = 0; i + FRAME <= count; i += FRAME)
		loudest = fmax(loudest, frame_level(on_air + i));
	for (i = 0; i + FRAME <= count; i += FRAME) {
		double level = frame_level(on_air + i);

		if (level > loudest * SPEECH_UNDER_LOUDEST) {
			sum += level * level;
			spoken++;
		}
	}
	s.peak_db = db(peak / LIMIT);
	s.speech_db = db(sqrt(sum / spoken) / LIMIT);
	s.outside_db = share_outside(count);
	return s;
}

static void scale_speech(double *samples, int count, double peak_db) {
	double by;
	int i;

	memcpy(sent, samples, count * sizeof(double));
	by = pow(10, (peak_db - measure(count).peak_db) / 20);
	for (i = 0; i < count; i++)
		samples[i] *= by;
}

static void check_speech(void) {
	static const double peaks_db[] = { -10, 4, 16 };
	static const int amounts[] = { 0, 3, 6, 10 };
	int count = read_speech(SPEECH_FILE, speech, 1);
	int is_held = 1;
	int is_louder = 1;
	int is_inside = 1;
	unsigned p;
	unsigned a;

	expect(count > TEST_SECONDS * RATE_HZ, "the speech is read");
	if (count <= TEST_SECONDS * RATE_HZ)
		return;
	count = TEST_SECONDS * RATE_HZ / BLOCK * BLOCK;
	for (p = 0; p < sizeof(peaks_db) / sizeof(peaks_db[0]); p++) {
		struct strength before = { 0, -100, 0 };

		scale_speech(speech, count, peaks_db[p]);
		for (a = 0; a < sizeof(amounts) / sizeof(amounts[0]); a++) {
			struct strength now;

			compress_all(speech, count, amounts[a]);
			if (a == 0)
				expect(!memcmp(sent, speech, count * sizeof(double)),
					"at 0 not one sample is changed");
			now = measure(count);
			printf("          peaks at %+3.0f dB, amount %2d: peak %+5.1f, speech %+6.1f, outside the passband %.0f dB\n",
				peaks_db[p], amounts[a], now.peak_db, now.speech_db, now.outside_db);
			if (a > 0 && now.peak_db > PEAK_SLACK_DB)
				is_held = 0;
			// speech over the limit is brought down to it by the least
			// amount, and is then louder for how high its peaks are
			if (a == 1 && peaks_db[p] > 0) {
				before.speech_db -= before.peak_db;
				now.speech_db -= now.peak_db;
			}
			if (a > 0 && now.speech_db < before.speech_db + 0.2)
				is_louder = 0;
			if (a == 1 && peaks_db[p] > 0)
				now.speech_db += now.peak_db;
			if (now.outside_db > -60)
				is_inside = 0;
			before = now;
		}
	}
	expect(is_held, "the peaks on the air are within half a dB of the limit");
	expect(is_louder, "more is louder");
	expect(is_inside, "nothing is sent beside the passband");
}

// a tone's strength on the air against what it is with the compressor off, and
// how much there is on the air that is not the tone
static double tone(double hz, double level_db, int amount, double *rest_db) {
	static double in[RATE_HZ * 2 / BLOCK * BLOCK];
	int count = sizeof(in) / sizeof(in[0]);
	complex double sum[2] = { 0, 0 };
	double power = 0;
	int off;
	int i;

	for (i = 0; i < count; i++)
		in[i] = LIMIT * pow(10, level_db / 20) * sin(2 * M_PI * hz * i / RATE_HZ);
	for (off = 1; off >= 0; off--) {
		compress_all(in, count, amount * !off);
		filter_all(tx_filter, sent, on_air, count);
		power = 0;
		// whole seconds, so that the tone goes round a whole number of times
		for (i = SETTLED; i < SETTLED + RATE_HZ; i++) {
			sum[off] += on_air[i] * cexp(-2 * M_PI * I * hz * i / RATE_HZ);
			power += creal(on_air[i] * conjf(on_air[i]));
		}
		if (!off)
			*rest_db = 10 * log10(fabs(power / RATE_HZ - pow(cabs(sum[0]) / RATE_HZ, 2))
				/ (power / RATE_HZ) + 1e-12);
	}
	return db(cabs(sum[0]) / cabs(sum[1]));
}

static void check_tones(void) {
	static const double tones_hz[] = { 400, 500, 1000, 2000, 2700, 2900 };
	double gain[6];
	double rest_db;
	double worst_db = -200;
	int is_even = 1;
	int i;

	for (i = 0; i < 6; i++) {
		gain[i] = tone(tones_hz[i], -30, 10, &rest_db);
		worst_db = fmax(worst_db, rest_db);
		printf("          %4.0f Hz, quiet, amount 10: %+.2f dB\n", tones_hz[i], gain[i]);
	}
	for (i = 1; i < 5; i++) {
		if (fabs(gain[i] - 10.5) > 1)
			is_even = 0;
	}
	expect(is_even, "a quiet tone from 500 to 2700 Hz is raised by 10.5 dB, within 1");
	expect(worst_db < -60, "and nothing is added to it, nor is there a seam between blocks");
	tone(1000, 12, 10, &rest_db);
	printf("          1000 Hz, 12 dB over the limit: the rest is %.0f dB\n", rest_db);
	expect(rest_db < -60, "nor to one 12 dB over the limit");
}

static void check_restart(void) {
	static double first[SAMPLES_MOST];
	int count = 3 * RATE_HZ / BLOCK * BLOCK;
	int is_silent = 1;
	int is_finite = 1;
	int i;

	compress_all(speech, count, 10);
	memcpy(first, sent, count * sizeof(double));
	compress_all(speech, count, 10);
	expect(!memcmp(first, sent, count * sizeof(double)), "an over has nothing in it of the one before");
	memset(first, 0, sizeof(first));
	compress_all(first, count, 10);
	for (i = 0; i < count; i++) {
		if (sent[i] != 0)
			is_silent = 0;
	}
	expect(is_silent, "silence stays silent");
	for (i = 0; i < count; i++)
		first[i] = 0.5 * (1 - 2 * ((i / 40) % 2));
	compress_all(first, count, 10);
	for (i = 0; i < count; i++) {
		if (!isfinite(sent[i]))
			is_finite = 0;
	}
	expect(is_finite && measure(count).peak_db < PEAK_SLACK_DB,
		"a full scale square wave does not get past the limit");
}

static void check_change(void) {
	static double in[RATE_HZ * 2 / BLOCK * BLOCK];
	int count = sizeof(in) / sizeof(in[0]);
	double largest = 0;
	int at;
	int i;

	for (i = 0; i < count; i++)
		in[i] = LIMIT * 0.05 * sin(2 * M_PI * 1000 * i / RATE_HZ);
	speech_compressor_set(3);
	speech_compressor_restart();
	for (at = 0; at + BLOCK <= count; at += BLOCK) {
		if (at >= count / 2)
			speech_compressor_set(10);
		speech_compressor_block(in + at);
	}
	for (i = SETTLED; i < count - 1; i++)
		largest = fmax(largest, fabs(in[i + 1] - in[i]));
	// no step between two samples is more than the louder tone's own
	expect(largest < LIMIT * 0.05 * pow(10, 10.5 / 20) * 2 * M_PI * 1000 / RATE_HZ * 1.05,
		"the amount is changed in the middle of an over without a click");
}

static void check_time(int count) {
	struct timespec from;
	struct timespec to;
	double ms;

	clock_gettime(CLOCK_THREAD_CPUTIME_ID, &from);
	compress_all(speech, count, 10);
	clock_gettime(CLOCK_THREAD_CPUTIME_ID, &to);
	ms = ((to.tv_sec - from.tv_sec) * 1e3 + (to.tv_nsec - from.tv_nsec) / 1e6) / (count / BLOCK);
	printf("          %.2f ms for a block of %.1f ms\n", ms, BLOCK_MS);
	expect(ms < BLOCK_MS / 4, "a block takes less than a quarter of its time");
}

static int process_file(const char *from, const char *to, int amount) {
	static int32_t out[SAMPLES_MOST / UP];
	struct wav_file wav;
	struct strength s;
	double scale = FILE_FULL / LIMIT;
	int count = read_speech(from, speech, CLIP_SAMPLE);
	int i;

	if (count <= 0) {
		printf("%s can not be read\n", from);
		return 1;
	}
	compress_all(speech, count, amount);
	s = measure(count);
	printf("%s, amount %d: peak %+.1f dB, speech %+.1f dB against the limit\n",
		from, amount, s.peak_db, s.speech_db);
	if (s.peak_db > 0)
		scale /= pow(10, s.peak_db / 20);
	for (i = 0; i < count / UP; i++)
		out[i] = (int32_t)lrint(crealf(on_air[i * UP]) * scale);
	if (wav_create(&wav, to, FILE_RATE_HZ, 2) < 0)
		return 1;
	wav_write(&wav, out, count / UP);
	return wav_close(&wav) < 0;
}

int main(int argc, char **argv) {
	forward = kiss_fft_alloc(MAX_BINS, 0, NULL, NULL);
	backward = kiss_fft_alloc(MAX_BINS, 1, NULL, NULL);
	tx_filter = filter_new(BLOCK, BLOCK + 1);
	filter_tune(tx_filter, 300.0 / RATE_HZ, 3000.0 / RATE_HZ, 5);
	if (speech_compressor_open() < 0)
		return 1;
	if (argc == 4)
		return process_file(argv[1], argv[2], atoi(argv[3]));
	printf("speech, compressed\n");
	check_speech();
	check_tones();
	check_restart();
	check_change();
	check_time(TEST_SECONDS * RATE_HZ / BLOCK * BLOCK);
	if (checks_failed > 0) {
		printf("%d checks failed\n", checks_failed);
		return 1;
	}
	printf("all passed\n");
	return 0;
}
