// SPDX-License-Identifier: GPL-3.0-or-later
//
// test_noise_blanker.c — what dsp/noise_blanker.c does to clicks, and that it
// leaves alone what is not one.
//
// It needs no radio. What the sound card gives is made here, hiss, stations and
// clicks through a filter like the card's, and the same for each run. What is
// wrong with what comes out is measured where the receiver listens, from 300 to
// 3000 Hz over a dial at 24 kHz, against what went in before the clicks.
//
// To see what it does to samples of a real radio, as start_check.c and record=
// keep them:
//
//     build/test_noise_blanker samples.raw out.raw
//
// writes them with the clicks taken out, and says how many samples that took.

#include <complex.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "sdr.h"
#include "noise_blanker.h"

#define BLOCK (MAX_BINS / 2)
#define RATE_HZ 96000
#define SAMPLES (256 * BLOCK)
#define LATE 256
#define SETTLED (8 * BLOCK)
#define HISS 1.0e5
#define LOW_HZ 14500.0
#define HIGH_HZ 41000.0
#define LISTENED_FROM_HZ 24300.0
#define LISTENED_TO_HZ 27000.0
#define BLOCK_MS (1000.0 * BLOCK / RATE_HZ)
#define CHANNELS 2

static int checks_failed;
static double hiss[SAMPLES];
static double station[SAMPLES];
static double clicks[SAMPLES];
static double mixed[SAMPLES];
static int32_t in[SAMPLES];
static int32_t out[SAMPLES];
static kiss_fft_cfg forward;

static void expect(int ok, const char *what) {
	if (ok) {
		printf("  ok      %s\n", what);
		return;
	}
	printf("  FAILED  %s\n", what);
	checks_failed++;
}

static double at_random(void) {
	return 2.0 * rand() / RAND_MAX - 1;
}

// a section of a Butterworth filter: what is under hz taken off, or over it
static void filter_section(double *x, double hz, double q, int is_low_kept) {
	double turn = 2 * M_PI * hz / RATE_HZ;
	double slope = sin(turn) / (2 * q);
	double middle = 1 + cos(turn);
	double side = -1;
	double x1 = 0;
	double x2 = 0;
	double y1 = 0;
	double y2 = 0;
	double y;
	int i;

	if (is_low_kept) {
		middle = 1 - cos(turn);
		side = 1;
	}
	for (i = 0; i < SAMPLES; i++) {
		y = (middle / 2 * (x[i] + 2 * side * x1 + x2) + 2 * cos(turn) * y1 - (1 - slope) * y2) / (1 + slope);
		x2 = x1;
		x1 = x[i];
		y2 = y1;
		y1 = y;
		x[i] = y;
	}
}

static void as_the_card_would(double *x) {
	filter_section(x, LOW_HZ, 0.541, 0);
	filter_section(x, LOW_HZ, 1.307, 0);
	filter_section(x, HIGH_HZ, 0.541, 1);
	filter_section(x, HIGH_HZ, 1.307, 1);
}

static double rms(const double *x, int count) {
	double sum = 0;
	int i;

	for (i = 0; i < count; i++)
		sum += x[i] * x[i];
	return sqrt(sum / count);
}

static void make_hiss(void) {
	double size;
	int i;

	for (i = 0; i < SAMPLES; i++)
		hiss[i] = at_random() + at_random() + at_random();
	as_the_card_would(hiss);
	size = rms(hiss, SAMPLES);
	for (i = 0; i < SAMPLES; i++)
		hiss[i] *= HISS / size;
}

// so many clicks a second, each over the hiss by so many dB before the filter
static void make_clicks(double a_second, double db) {
	double size = HISS * pow(10, db / 20);
	int i;

	memset(clicks, 0, sizeof(clicks));
	for (i = 0; i < SAMPLES; i++) {
		if ((at_random() + 1) / 2 < a_second / RATE_HZ)
			clicks[i] = size * (0.4 + 0.6 * fabs(at_random()));
	}
	as_the_card_would(clicks);
}

// arcs at the top of each half of the mains' cycle, six in a millisecond
static void make_arcs(double db) {
	double size = HISS * pow(10, db / 20);
	int i;
	int k;

	memset(clicks, 0, sizeof(clicks));
	for (i = 0; i < SAMPLES - RATE_HZ / 1000; i += RATE_HZ / 120) {
		for (k = 0; k < 6; k++)
			clicks[i + rand() % (RATE_HZ / 1000)] += size * at_random();
	}
	as_the_card_would(clicks);
}

// CW at 20 words a minute with edges of so many ms, or a steady carrier
static void make_station(double hz, double db, double edge_ms) {
	double size = HISS * sqrt(2) * pow(10, db / 20);
	double most = edge_ms * RATE_HZ / 1000;
	double edge = 0;
	int is_down;
	int i;

	for (i = 0; i < SAMPLES; i++) {
		is_down = edge_ms == 0 || i / (RATE_HZ * 6 / 100) % 2;
		if (edge_ms == 0)
			edge = most = 1;
		else if (is_down)
			edge = fmin(edge + 1, most);
		else
			edge = fmax(edge - 1, 0);
		station[i] = size * (0.5 - 0.5 * cos(M_PI * edge / most)) * sin(2 * M_PI * hz * i / RATE_HZ);
	}
}

static void add_up(int has_station, int has_clicks) {
	int i;

	for (i = 0; i < SAMPLES; i++) {
		mixed[i] = hiss[i] + has_station * station[i];
		in[i] = (int32_t)lrint(fmax(INT32_MIN, fmin(INT32_MAX, mixed[i] + has_clicks * clicks[i])));
	}
}

static void take_out(void) {
	int i;

	noise_blanker_set(0);
	memcpy(out, in, BLOCK * sizeof(*out));
	noise_blanker_block(out);
	noise_blanker_set(1);
	memcpy(out, in, sizeof(out));
	for (i = 0; i < SAMPLES; i += BLOCK)
		noise_blanker_block(out + i);
}

static double changed_percent(void) {
	int count = 0;
	int i;

	for (i = SETTLED; i < SAMPLES; i++)
		count += out[i] != in[i - LATE];
	return 100.0 * count / (SAMPLES - SETTLED);
}

// the power of a signal where the receiver listens
static double heard(const double *x) {
	static complex float samples[SAMPLES];
	static complex float bins[SAMPLES];
	double sum = 0;
	int i;

	for (i = 0; i < SAMPLES; i++)
		samples[i] = (float)(x[i] * (0.5 - 0.5 * cos(2 * M_PI * i / SAMPLES)));
	kiss_fft(forward, (const kiss_fft_cpx *)samples, (kiss_fft_cpx *)bins);
	for (i = (int)(LISTENED_FROM_HZ * SAMPLES / RATE_HZ); i < LISTENED_TO_HZ * SAMPLES / RATE_HZ; i++)
		sum += crealf(bins[i]) * crealf(bins[i]) + cimagf(bins[i]) * cimagf(bins[i]);
	return sum + 1;
}

static double db(double power) {
	return 10 * log10(power);
}

// what is wrong with these samples, so many late, in dB against something
static double wrong_db(const int32_t *samples, int late, const double *against) {
	static double wrong[SAMPLES];
	int i;

	for (i = 0; i < SAMPLES; i++) {
		wrong[i] = 0;
		if (i >= SETTLED)
			wrong[i] = samples[i] - mixed[i - late];
	}
	return db(heard(wrong) / heard(against));
}

static void check_what_is_no_click(void) {
	int i;
	int is_same = 1;

	printf("what is no click:\n");
	add_up(0, 0);
	memcpy(out, in, sizeof(out));
	noise_blanker_set(0);
	for (i = 0; i < SAMPLES; i += BLOCK)
		noise_blanker_block(out + i);
	expect(!memcmp(out, in, sizeof(out)), "when it is off nothing is touched, and nothing is late");
	take_out();
	printf("          %.4f%% of the hiss changed\n", changed_percent());
	expect(changed_percent() < 0.01, "hiss is left alone, and is 256 samples late");
	make_station(19000, 40, 5);
	add_up(1, 0);
	take_out();
	printf("          %.4f%% changed beside strong CW\n", changed_percent());
	expect(changed_percent() < 0.05, "strong CW 5 kHz away does not set it off");
	make_station(24700, 40, 5);
	add_up(1, 0);
	take_out();
	printf("          wrong with strong CW that is listened to: %.1f dB under it\n", -wrong_db(out, LATE, station));
	expect(wrong_db(out, LATE, station) < -38, "strong CW that is listened to stays clean");
	make_station(24700, 82, 0);
	add_up(1, 0);
	take_out();
	expect(changed_percent() < 0.01, "a carrier near the most the card can give is left alone");
	memset(in, 0, sizeof(in));
	take_out();
	for (i = 0; i < SAMPLES; i++)
		is_same = is_same && out[i] == 0;
	expect(is_same, "silence is silence");
}

static void clicks_go(const char *what, double least_db) {
	double before;
	double after;
	char said[100];

	take_out();
	before = wrong_db(in, 0, hiss);
	after = wrong_db(out, LATE, hiss);
	printf("          against the hiss: %+.1f dB before, %+.1f after, %.1f%% of the samples filled\n",
		before, after, changed_percent());
	snprintf(said, sizeof(said), "%s: at least %.0f dB is taken off", what, least_db);
	expect(before - after > least_db, said);
}

static void check_clicks(void) {
	printf("clicks:\n");
	make_clicks(80, 45);
	add_up(0, 1);
	clicks_go("ignition", 18);
	make_station(33000, 30, 5);
	add_up(1, 1);
	clicks_go("ignition beside a strong station", 15);
	make_arcs(40);
	add_up(0, 1);
	clicks_go("arcs on a power line", 15);
	make_clicks(4, 90);
	add_up(0, 1);
	clicks_go("a few, as strong as the card can give", 40);
}

static void check_restart(void) {
	int i;
	int is_same = 1;

	make_clicks(80, 45);
	add_up(0, 1);
	take_out();
	noise_blanker_restart();
	memcpy(out, in, BLOCK * sizeof(*out));
	noise_blanker_block(out);
	for (i = 0; i < LATE; i++)
		is_same = is_same && out[i] == 0;
	expect(is_same, "after a restart nothing from before is heard");
}

static void check_time(void) {
	struct timespec from;
	struct timespec to;
	double ms;

	make_arcs(40);
	add_up(0, 1);
	clock_gettime(CLOCK_THREAD_CPUTIME_ID, &from);
	take_out();
	clock_gettime(CLOCK_THREAD_CPUTIME_ID, &to);
	ms = ((to.tv_sec - from.tv_sec) * 1e3 + (to.tv_nsec - from.tv_nsec) / 1e6) / (SAMPLES / BLOCK);
	printf("          a block of %.1f ms takes %.2f ms\n", BLOCK_MS, ms);
	expect(ms < BLOCK_MS / 5, "it is quick enough");
}

// a file of samples, the receiver's and the microphone's by turns. The clicks
// are taken out of the receiver's
static int work_on_a_file(const char *from, const char *to) {
	static int32_t both[BLOCK * CHANNELS];
	static int32_t samples[BLOCK];
	static int32_t before[LATE + BLOCK];
	FILE *in_file = fopen(from, "rb");
	FILE *out_file = fopen(to, "wb");
	long filled = 0;
	long count = 0;
	int i;

	if (in_file == NULL || out_file == NULL) {
		printf("%s or %s does not open\n", from, to);
		return 1;
	}
	noise_blanker_set(1);
	while (fread(both, sizeof(both), 1, in_file) == 1) {
		memmove(before, before + BLOCK, LATE * sizeof(*before));
		for (i = 0; i < BLOCK; i++)
			samples[i] = before[LATE + i] = both[i * CHANNELS];
		noise_blanker_block(samples);
		for (i = 0; i < BLOCK; i++) {
			filled += samples[i] != before[i];
			both[i * CHANNELS] = samples[i];
		}
		count += BLOCK;
		fwrite(both, sizeof(both), 1, out_file);
	}
	fclose(in_file);
	fclose(out_file);
	if (count > 0)
		printf("%.3f%% of %ld samples filled\n", 100.0 * filled / count, count);
	return 0;
}

int main(int argc, char **argv) {
	if (argc == 3)
		return work_on_a_file(argv[1], argv[2]);
	forward = kiss_fft_alloc(SAMPLES, 0, NULL, NULL);
	if (forward == NULL)
		return 1;
	srand(1);
	make_hiss();
	check_what_is_no_click();
	check_clicks();
	check_restart();
	check_time();
	if (checks_failed) {
		printf("%d checks failed\n", checks_failed);
		return 1;
	}
	printf("all checks passed\n");
	return 0;
}
