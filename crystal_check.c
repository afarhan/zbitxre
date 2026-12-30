// SPDX-License-Identifier: GPL-3.0-or-later
//
// crystal_check.c — the Si5351's crystal, measured against a carrier whose
// frequency is known: WWV, CHU, or a signal generator near by.
//
// Asked for by KK4DAS on 28 December 2026, so that [tcxo] cal in
// hw_settings.ini can be checked and set at the radio. It only listens: it
// tunes nothing, sets nothing and writes nothing.
//
// THE SUM
//
// Both of the radio's oscillators come from the one crystal. The Si5351 makes
// each by multiplying the crystal by a number it is given, so if the crystal
// is X, the receiver's oscillator is X times mv and the BFO is X times mb. A
// carrier at F is heard by the sound card at
//
//     H = F - X (mv - mb)
//
// H is measured by dsp/carrier.c, F is known, and hw/si5351.c gives mv and mb,
// so
//
//     X = (F - H) / (mv - mb)
//
// WHY THE CHIP'S OWN NUMBERS
//
// The chip can not be put on just any frequency. As hw/si5351.c sets it, it
// moves in steps of about 3 Hz at the frequencies used here, and it is put on
// the step below the one asked for. At 10 MHz that is up to 0.3 parts per
// million, more than what is to be measured. So the sum uses what the chip was
// really given, and not the frequency that was asked of it; and it does not
// matter what mode the radio is in, or that CW is tuned to one side.
//
// THE SOUND CARD'S CLOCK
//
// The sound card has a crystal of its own, and H is measured by it. H is about
// 24000 Hz, so a card 50 parts per million fast says 1.2 Hz too little, on
// every band alike. This was left out at first. On 28 December 2026 KK4DAS's
// sbitx v3 was found by it to be 1.6 parts per million low on WWV at 20 MHz
// and 3.5 low at 2.5 MHz, which can not both be: its card is 200 fast, 4.8 Hz.
// So dsp/card_clock.c times the card during the same minute, and H is put
// right by what it finds. If the card can not be timed the crystal is worked
// out all the same, but is_card_timed says that it is not to be used.
//
// SPOILED
//
// The oscillators must stay where they are for the minute that it takes. If
// either is set again, or the radio transmits, it is SPOILED, and has to be
// begun again.
//
// The first blocks after it is begun are let go by: the sound card still has
// some in hand from before the radio was tuned.
//
// The audio thread gives the blocks with crystal_check_take(). Everything
// else is for the radio's own thread, and which of the two has the samples is
// told by the state: the audio thread touches them only while LISTENING.
// crystal_check_stop() does not wait for a block that is being taken, so the
// next begin is refused until the audio thread has let go.

#include <math.h>
#include <stdatomic.h>

#include "card_clock.h"
#include "crystal_check.h"
#include "key.h"
#include "si5351.h"

#define BFO_CLOCK 1
#define OSCILLATOR_CLOCK 2
#define SEARCH_PPM 50.0
#define STEADY_PPM 0.1
#define STEADY_LEAST_HZ 0.5
#define MILLION 1e6
#define BLOCKS_LET_GO 30
#define RECEIVER_HEARS_MIN_HZ 10000.0
#define RECEIVER_HEARS_MAX_HZ 38000.0

static atomic_int state = CRYSTAL_CHECK_IDLE;
static atomic_int is_block_being_taken;
static uint32_t reference;
static double multiplier;
static int times_set;
static int blocks_to_let_go;

static double multiplier_now(void) {
	return si5351_multiplier(OSCILLATOR_CLOCK) - si5351_multiplier(BFO_CLOCK);
}

static double larger(double a, double b) {
	if (a > b)
		return a;
	return b;
}

static double smaller(double a, double b) {
	if (a < b)
		return a;
	return b;
}

int crystal_check_begin(uint32_t reference_hz) {
	double about_hz;

	if (reference_hz < CRYSTAL_CHECK_REFERENCE_MIN_HZ
			|| reference_hz > CRYSTAL_CHECK_REFERENCE_MAX_HZ)
		return -1;
	atomic_store(&state, CRYSTAL_CHECK_IDLE);
	if (atomic_load(&is_block_being_taken))
		return -1;
	if (si5351_multiplier(OSCILLATOR_CLOCK) <= 0 || si5351_multiplier(BFO_CLOCK) <= 0)
		return -1;
	reference = reference_hz;
	times_set = si5351_times_set();
	multiplier = multiplier_now();
	about_hz = reference - si5351_crystal() * multiplier;
	// the radio is to be tuned to the reference first
	if (about_hz < RECEIVER_HEARS_MIN_HZ || about_hz > RECEIVER_HEARS_MAX_HZ)
		return -1;
	carrier_begin(about_hz);
	card_clock_begin();
	blocks_to_let_go = BLOCKS_LET_GO;
	atomic_store(&state, CRYSTAL_CHECK_LISTENING);
	return 0;
}

void crystal_check_stop(void) {
	atomic_store(&state, CRYSTAL_CHECK_IDLE);
}

enum crystal_check_state crystal_check_state(void) {
	return atomic_load(&state);
}

int crystal_check_seconds(void) {
	return carrier_seconds_taken();
}

static void become(int next) {
	int listening = CRYSTAL_CHECK_LISTENING;

	// unless it was stopped meanwhile
	atomic_compare_exchange_strong(&state, &listening, next);
}

void crystal_check_take(const int32_t *from_receiver, int frames, int is_transmitting) {
	atomic_store(&is_block_being_taken, 1);
	if (atomic_load(&state) == CRYSTAL_CHECK_LISTENING) {
		if (is_transmitting || si5351_times_set() != times_set)
			become(CRYSTAL_CHECK_SPOILED);
		else if (blocks_to_let_go > 0)
			blocks_to_let_go--;
		else {
			card_clock_take(key_now_us(), frames);
			if (carrier_take(from_receiver, frames))
				become(CRYSTAL_CHECK_HEARD);
		}
	}
	atomic_store(&is_block_being_taken, 0);
}

int crystal_check_finish(struct crystal_check_result *result) {
	double search_hz = smaller(reference * SEARCH_PPM / MILLION, CARRIER_SEARCH_MAX_HZ);
	double steady_hz = larger(reference * STEADY_PPM / MILLION, STEADY_LEAST_HZ);
	double heard_hz;
	double crystal;

	if (atomic_load(&state) != CRYSTAL_CHECK_HEARD)
		return -1;
	atomic_store(&state, CRYSTAL_CHECK_IDLE);
	if (carrier_measure(search_hz, steady_hz, &result->carrier) < 0)
		return -1;
	result->card_ppm = 0;
	result->is_card_timed = card_clock_measure(&result->card_ppm) == 0;
	heard_hz = result->carrier.hz * (1 + result->card_ppm / MILLION);
	crystal = (reference - heard_hz) / multiplier;
	result->crystal_now_hz = si5351_crystal();
	result->crystal_hz = (uint32_t)lround(crystal);
	result->error_ppm = (result->crystal_now_hz / crystal - 1) * MILLION;
	result->error_hz = reference * result->error_ppm / MILLION;
	return 0;
}
