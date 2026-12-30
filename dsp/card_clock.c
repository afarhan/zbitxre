// SPDX-License-Identifier: GPL-3.0-or-later
//
// card_clock.c — how fast the sound card's clock really runs, in parts per
// million over the 96000 samples a second it is meant to give.
//
// Any frequency measured from the card's samples is wrong by as much as the
// card's clock is. On KK4DAS's sbitx v3 the clock was found to be 200 parts
// per million fast, on 28 December 2026, which is 4.8 Hz at the 24 kHz where
// a carrier is heard, and it spoiled what crystal_check.c said.
//
// The card is timed by the computer's clock, which the network keeps right.
// card_clock_take() is told of each block as it comes, and by which
// microsecond. A block that comes late says nothing of the card: the thread
// was held up. But of the hundred or so in a second some are on time, so the
// least late of each second is kept, and how that moves from one second to
// the next is how far the card's clock is off.
//
// When the thread is held up for long, hw/audio.c drops blocks, and from then
// on everything is later by what was dropped. It shows as a jump of 10 ms or
// more between two seconds, where a clock 1000 parts per million off moves by
// 1 ms. Such a second is left out, and the others are used. When too few are
// left, or the clock seems further off than any crystal is, there is no
// answer.
//
// Timed over a minute, the answer is good to about one part per million, and
// what the computer's clock is off is added to it. That is next to nothing
// when the network sets it. Without a network it can be some 20 parts per
// million, which is 0.5 Hz at 24 kHz.
//
// The audio thread calls card_clock_take(), which waits for nothing.
// card_clock_measure() is for another thread, once that has stopped.

#include "audio.h"
#include "card_clock.h"

#define SECONDS_MAX 90
#define STEPS_LEAST 30
#define JUMP_US 5000.0
#define FAST_MAX_PPM 1000.0
#define MILLION 1e6

static double least_late_us[SECONDS_MAX];
static int seconds_begun;
static int64_t began_us;
static int64_t frames_taken;

void card_clock_begin(void) {
	seconds_begun = 0;
	frames_taken = 0;
}

void card_clock_take(int64_t now_us, int frames) {
	int second = frames_taken / AUDIO_RATE_HZ;
	double late_us;

	if (second >= SECONDS_MAX)
		return;
	if (frames_taken == 0)
		began_us = now_us;
	late_us = now_us - began_us - frames_taken * MILLION / AUDIO_RATE_HZ;
	if (second == seconds_begun) {
		least_late_us[second] = late_us;
		seconds_begun++;
	}
	if (late_us < least_late_us[second])
		least_late_us[second] = late_us;
	frames_taken += frames;
}

int card_clock_measure(double *fast_ppm) {
	double step_us;
	double sum_us = 0;
	int steps = 0;
	int i;

	// the last second may not be a whole one
	for (i = 1; i < seconds_begun - 1; i++) {
		step_us = least_late_us[i] - least_late_us[i - 1];
		if (step_us > JUMP_US || step_us < -JUMP_US)
			continue;
		sum_us += step_us;
		steps++;
	}
	if (steps < STEPS_LEAST)
		return -1;
	// a clock that is fast brings its samples early: so many microseconds in
	// each second are as many parts per million
	*fast_ppm = -sum_us / steps;
	if (*fast_ppm > FAST_MAX_PPM || *fast_ppm < -FAST_MAX_PPM)
		return -1;
	return 0;
}
