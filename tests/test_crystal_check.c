// SPDX-License-Identifier: GPL-3.0-or-later
//
// test_crystal_check.c — that the Si5351's crystal is measured rightly
// against a carrier, and that a carrier that can not be trusted is not.
//
// It needs no radio; it is built with tests/hw_stand_ins.c. The radio is
// set up as an sbitx v3 and tuned, and is told its crystal is one thing
// while the test makes it another. What the sound card would then hear is
// worked out by hw_stand_ins.c from the registers the Si5351 was given, as its
// data sheet has them, and not from anything crystal_check.c says; samples of
// it are handed to the radio a block at a time, and the crystal that comes out
// is set against the one that was put in.
//
// The signals are a bare carrier, as a generator's; the same in noise; and
// one like WWV's, with its tones of 500 and 600 Hz, its 100 Hz subcarrier and
// a click each second, fading and moved about by the ionosphere. Then come
// those that must be refused: nothing but noise, two carriers, a generator
// that drifts, one that overloads the receiver, and a radio that is tuned or
// transmits while it listens.
//
// The sound card's own clock is made to run fast and slow, its blocks to come
// late by up to 3 ms, and some to go missing, and the crystal must come out
// the same. A card further off than any crystal is must not be believed.

#include <complex.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "audio.h"
#include "crystal_check.h"
#include "hw_stand_ins.h"
#include "sdr.h"
#include "si5351.h"

#define ANSWER_MAX 100
#define SECONDS_AT_MOST 70
#define BLOCKS_AT_MOST (SECONDS_AT_MOST * AUDIO_RATE_HZ / AUDIO_BLOCK_FRAMES)
#define SOME_BLOCKS 200
#define MILLION 1e6

struct signal {
	double level;
	double noise;
	double tones;
	double fade;
	double doppler_hz;
	double drift_hz;
	double second_level;
	double second_hz;
};

static const struct signal bare = { .level = 1e7 };
static const struct signal noisy = { .level = 1e6, .noise = 1e7 };
static const struct signal like_wwv = { .level = 1e7, .noise = 1e7, .tones = 0.5,
	.fade = 0.95, .doppler_hz = 0.3 };
static const struct signal only_noise = { .noise = 1e7 };
static const struct signal two = { .level = 1e7, .second_level = 0.8e7, .second_hz = 170 };
static const struct signal drifting = { .level = 1e7, .drift_hz = 10 };
static const struct signal overloading = { .level = 2.14e9 };

static int32_t receiver[AUDIO_BLOCK_FRAMES];
static int32_t microphone[AUDIO_BLOCK_FRAMES];
static int32_t speaker[AUDIO_BLOCK_FRAMES];
static int32_t transmitter[AUDIO_BLOCK_FRAMES];
static double seconds;
static double phase;
static int late_us_at_most;
static int blocks_to_a_drop;
static int checks_failed;

static void expect(int ok, const char *what) {
	if (ok) {
		printf("  ok      %s\n", what);
		return;
	}
	printf("  FAILED  %s\n", what);
	checks_failed++;
}

static void ask(const char *request) {
	char asked[ANSWER_MAX];
	char answer[ANSWER_MAX];

	snprintf(asked, sizeof(asked), "%s", request);
	sdr_request(asked, answer);
}

static void tune(long hz) {
	char request[ANSWER_MAX];

	snprintf(request, sizeof(request), "r1:freq=%ld", hz);
	ask(request);
}

static double some_noise(void) {
	double a = (rand() + 1.0) / (RAND_MAX + 1.0);
	double b = rand() / (RAND_MAX + 1.0);

	return sqrt(-2 * log(a)) * cos(2 * M_PI * b);
}

static double tones_of_wwv(double t) {
	double into_second = fmod(t, 1.0);
	double tone_hz = 500;

	if (into_second < 0.005)
		return 2 * sin(2 * M_PI * 1000 * t);
	if (into_second < 0.03 || into_second > 0.99)
		return 0;
	if (fmod(t, 40) > 20)
		tone_hz = 600;
	return sin(2 * M_PI * tone_hz * t) + 0.3 * sin(2 * M_PI * 100 * t);
}

static void hand_over_a_block(const struct signal *s, double at_hz) {
	struct audio_block block = { receiver, microphone, speaker, transmitter,
		AUDIO_BLOCK_FRAMES };
	double hz;
	double level;
	double sample;
	int i;

	for (i = 0; i < AUDIO_BLOCK_FRAMES; i++) {
		hz = at_hz + s->doppler_hz * sin(2 * M_PI * seconds / 17)
			+ s->drift_hz * seconds / CARRIER_SECONDS;
		phase = fmod(phase + 2 * M_PI * hz / AUDIO_RATE_HZ, 2 * M_PI);
		level = s->level * (1 - s->fade * (0.5 + 0.5 * sin(2 * M_PI * seconds / 11)));
		sample = level * cos(phase);
		if (s->tones > 0)
			sample *= 1 + s->tones * tones_of_wwv(seconds);
		if (s->second_level > 0)
			sample += s->second_level * cos(2 * M_PI * (at_hz + s->second_hz) * seconds);
		if (s->noise > 0)
			sample += s->noise * some_noise();
		receiver[i] = (int32_t)sample;
		seconds += 1.0 / AUDIO_RATE_HZ;
	}
	hw_stand_in_block(&block);
}

static int listen_to(const struct signal *s, uint32_t reference_hz, double crystal_hz,
		struct crystal_check_result *result) {
	double at_hz = hw_stand_in_heard_at(reference_hz, crystal_hz);
	int i;

	seconds = 0;
	if (crystal_check_begin(reference_hz) < 0)
		return -1;
	for (i = 0; i < BLOCKS_AT_MOST && crystal_check_state() == CRYSTAL_CHECK_LISTENING; i++) {
		if (late_us_at_most > 0)
			hw_stand_in_block_late(rand() % late_us_at_most);
		if (blocks_to_a_drop > 0 && i % blocks_to_a_drop == blocks_to_a_drop - 1)
			hw_stand_in_blocks_dropped(3);
		hand_over_a_block(s, at_hz);
	}
	hw_stand_in_block_late(0);
	return crystal_check_finish(result);
}

static void check_measured(const char *what, const struct signal *s, uint32_t reference_hz,
		double crystal_hz, double within_ppm) {
	struct crystal_check_result result;
	char said[200];
	double off_ppm;
	int ok;

	tune(reference_hz);
	if (listen_to(s, reference_hz, crystal_hz, &result) < 0) {
		expect(0, what);
		return;
	}
	off_ppm = (result.crystal_hz / crystal_hz - 1) * MILLION;
	ok = result.carrier.finding == CARRIER_GOOD && fabs(off_ppm) <= within_ppm;
	snprintf(said, sizeof(said),
		"%s, %.3f MHz: crystal %.0f, measured %u, off %+.3f ppm (%.0f dB, spread %.2f Hz)",
		what, reference_hz / MILLION, crystal_hz, (unsigned)result.crystal_hz, off_ppm,
		result.carrier.strength_db, result.carrier.spread_hz);
	expect(ok, said);
}

static void check_refused(const char *what, const struct signal *s,
		enum carrier_finding finding) {
	struct crystal_check_result result;
	char said[200];
	int ok;

	tune(10000000);
	ok = listen_to(s, 10000000, 25000869, &result) == 0;
	if (!ok) {
		expect(0, what);
		return;
	}
	snprintf(said, sizeof(said), "%s (%.0f dB, spread %.2f Hz)", what,
		result.carrier.strength_db, result.carrier.spread_hz);
	expect(result.carrier.finding == finding, said);
}

static void check_the_sum(void) {
	struct crystal_check_result result;

	tune(10000000);
	if (listen_to(&bare, 10000000, 25000869 + 25, &result) < 0) {
		expect(0, "the radio's error is worked out");
		return;
	}
	// the crystal is faster than the radio thinks, so it tunes high, and what
	// it shows for a station is low
	expect(result.crystal_now_hz == 25000869 && fabs(result.error_ppm + 1) < 0.05
			&& fabs(result.error_hz + 10) < 0.5,
		"a crystal 1 ppm faster than was thought is told as -1 ppm, -10 Hz at 10 MHz");
	expect(si5351_crystal() == 25000869, "and the crystal in use is left as it was");
}

static void check_the_card(void) {
	struct crystal_check_result result;

	late_us_at_most = 3000;
	hw_stand_in_card_clock(200);
	check_measured("a sound card 200 ppm fast", &bare, 2500000, 25000903, 0.05);
	expect(listen_to(&bare, 2500000, 25000903, &result) == 0 && result.is_card_timed
			&& fabs(result.card_ppm - 200) < 3,
		"and it is said to be 200 ppm fast");
	blocks_to_a_drop = 1500;
	check_measured("the same, and blocks lost", &bare, 2500000, 25000903, 0.05);
	blocks_to_a_drop = 0;
	hw_stand_in_card_clock(-300);
	check_measured("one 300 ppm slow", &like_wwv, 10000000, 25000903, 0.1);
	hw_stand_in_card_clock(1500);
	expect(listen_to(&bare, 10000000, 25000903, &result) == 0 && !result.is_card_timed,
		"one that seems 1500 ppm fast is not believed");
	hw_stand_in_card_clock(0);
	blocks_to_a_drop = 40;
	expect(listen_to(&bare, 10000000, 25000903, &result) == 0 && !result.is_card_timed,
		"nor is one that loses blocks every second");
	blocks_to_a_drop = 0;
	late_us_at_most = 0;
}

static void check_spoiled(void) {
	struct crystal_check_result result;
	double at_hz;
	int i;

	tune(10000000);
	at_hz = hw_stand_in_heard_at(10000000, 25000869);
	expect(crystal_check_begin(10000000) == 0, "it begins again");
	for (i = 0; i < SOME_BLOCKS; i++)
		hand_over_a_block(&bare, at_hz);
	tune(10001000);
	tune(10000000);
	hand_over_a_block(&bare, at_hz);
	expect(crystal_check_state() == CRYSTAL_CHECK_SPOILED
			&& crystal_check_finish(&result) < 0,
		"tuned away and back while it listens, it is spoiled");

	crystal_check_begin(10000000);
	ask("tx=on");
	hand_over_a_block(&bare, at_hz);
	ask("tx=off");
	expect(crystal_check_state() == CRYSTAL_CHECK_SPOILED,
		"when the radio transmits, it is spoiled");

	crystal_check_begin(10000000);
	crystal_check_stop();
	hand_over_a_block(&bare, at_hz);
	expect(crystal_check_state() == CRYSTAL_CHECK_IDLE, "stopped, it stays stopped");
	expect(crystal_check_begin(15000000) < 0,
		"a carrier the radio is not tuned to is refused");
	expect(crystal_check_begin(100000) < 0, "and one it can not hear");
}

static void time_the_measure(void) {
	struct carrier_result result;
	struct timespec before;
	struct timespec after;

	clock_gettime(CLOCK_MONOTONIC, &before);
	carrier_measure(500, 1, &result);
	clock_gettime(CLOCK_MONOTONIC, &after);
	printf("  the working out takes %.0f ms\n", (after.tv_sec - before.tv_sec) * 1e3
		+ (after.tv_nsec - before.tv_nsec) / MILLION);
}

int main(void) {
	printf("the crystal, against a carrier:\n");
	srand(1);
	hw_stand_in_radio_with("sbitxv3", "[tcxo]\ncal=25000869\n");
	if (setup() < 0) {
		printf("the radio did not open\n");
		return EXIT_FAILURE;
	}
	ask("r1:mode=USB");
	check_measured("a bare carrier", &bare, 10000000, 25000869, 0.03);
	time_the_measure();
	check_measured("a bare carrier", &bare, 2500000, 25000500, 0.03);
	check_measured("a bare carrier", &bare, 20000000, 25001300, 0.03);
	check_measured("a radio 30 ppm off", &bare, 14100000, 25001619, 0.03);
	check_measured("a carrier 20 dB under the noise", &noisy, 10000000, 25000900, 0.05);
	check_measured("one like WWV", &like_wwv, 5000000, 25000840, 0.1);
	check_measured("one like WWV", &like_wwv, 10000000, 25000840, 0.1);
	check_measured("one like WWV", &like_wwv, 15000000, 25000900, 0.1);
	ask("r1:mode=CW");
	check_measured("in CW", &bare, 10000000, 25000840, 0.03);
	ask("r1:mode=LSB");
	check_measured("in LSB", &bare, 7850000, 25000840, 0.03);
	ask("r1:mode=USB");
	check_the_sum();
	check_the_card();
	check_refused("noise alone is weak", &only_noise, CARRIER_WEAK);
	check_refused("two carriers are unclear", &two, CARRIER_UNCLEAR);
	check_refused("one that drifts 10 Hz is unsteady", &drifting, CARRIER_UNSTEADY);
	check_refused("one that overloads is too strong", &overloading, CARRIER_TOO_STRONG);
	check_spoiled();

	teardown();
	if (checks_failed) {
		printf("the crystal: %d checks FAILED\n", checks_failed);
		return EXIT_FAILURE;
	}
	printf("the crystal: all checks passed\n");
	return EXIT_SUCCESS;
}
