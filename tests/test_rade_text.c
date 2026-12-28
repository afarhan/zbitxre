// SPDX-License-Identifier: GPL-3.0-or-later
//
// test_rade_text.c — the callsign that goes with RADE version 2's speech, sent
// and heard.
//
// It needs no radio. The bits sent are held to those FreeDV's own code gave for
// the same callsigns, freedv-backend at commit 01468cc, run on 28 December 2026.
// The hearing is tried from every place in the text, through noise that hides
// one symbol in six, through a symbol lost, and on noise alone.
//
// The two were also compared that day outside this test, a symbol at a time over
// 90,000 of them with noise, fades, lost symbols and changes of callsign: every
// bit was the same, and every text came at the same symbol.

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "rade_text.h"

#define SHORT_CALL "KK4DAS"
#define LONG_CALL "VE3/KG6AOV/MM"
#define SYMBOLS_A_SECOND 25
#define NOISE_SEED 20261228
#define WEAK_NOISE 1.0
#define WEAK_RUNS 10
#define WEAK_CYCLES 12
#define NOISE_SYMBOLS 5000
#define SLIP_AFTER 500

static const char short_bits[] =
	"10011110111011101010101011100010010000100001001010110100"
	"10011011101101101010011011000101110011001101110000110011";
static const char long_bits[] =
	"10110001000011110110111100111000000011110010001101101000"
	"10011001101001010110011011111110000101010101010111100001"
	"00101000011000010000100101011011100110001111100101111011"
	"10110011010000101000000010111011001101001001000000110111";

static int checks_failed;

static void expect(int ok, const char *what) {
	if (ok) {
		printf("  ok      %s\n", what);
		return;
	}
	printf("  FAILED  %s\n", what);
	checks_failed++;
}

static double evenly(void) {
	return (rand() + 1.0) / (RAND_MAX + 2.0);
}

static float noise(double level) {
	return (float)(level * sqrt(-2 * log(evenly())) * cos(2 * M_PI * evenly()));
}

static int is_sent(const char *text, const char *bits) {
	struct rade_text_tx tx;
	int count = (int)strlen(bits);
	int same = 1;
	int i;

	rade_text_tx_set(&tx, text);
	for (i = 0; i < 2 * count; i++)
		same &= (rade_text_tx_next(&tx) < 0) == (bits[i % count] == '1');
	return same;
}

// how many symbols until the text is heard, begun so far into it; -1 if it is
// not, or if another is
static int heard_after(const char *text, int from, double level, int most, int slip_at) {
	struct rade_text_tx tx;
	struct rade_text_rx rx;
	char heard[RADE_TEXT_ROOM];
	int i;

	rade_text_tx_set(&tx, text);
	rade_text_rx_clear(&rx);
	for (i = 0; i < from; i++)
		rade_text_tx_next(&tx);
	for (i = 0; i < most; i++) {
		if (i == slip_at)
			rade_text_tx_next(&tx);
		if (!rade_text_rx_symbol(&rx, rade_text_tx_next(&tx) + noise(level), heard))
			continue;
		if (strcmp(heard, text))
			return -1;
		if (i > slip_at)
			return i + 1;
	}
	return -1;
}

static void test_every_start(const char *text, int blocks, int most) {
	int longest = 0;
	int is_all = 1;
	int from;
	int took;
	char said[128];

	// a text of more blocks at fewer places, each taking longer
	for (from = 0; from < blocks * RADE_TEXT_BITS; from += 2 * blocks - 1) {
		took = heard_after(text, from, 0, most, -1);
		if (took < 0)
			is_all = 0;
		if (took > longest)
			longest = took;
	}
	snprintf(said, sizeof(said), "%s is heard from wherever one begins, in %.1f s at the most",
		text, (double)longest / SYMBOLS_A_SECOND);
	expect(is_all, said);
}

static void test_weak(void) {
	int heard = 0;
	int run;
	char said[128];

	for (run = 0; run < WEAK_RUNS; run++)
		if (heard_after(SHORT_CALL, run * 11, WEAK_NOISE, WEAK_CYCLES * RADE_TEXT_BITS, -1) > 0)
			heard++;
	snprintf(said, sizeof(said), "with noise as strong as the symbols it is heard %d times of %d",
		heard, WEAK_RUNS);
	expect(heard == WEAK_RUNS, said);
}

static void test_noise(void) {
	struct rade_text_rx rx;
	char heard[RADE_TEXT_ROOM];
	int false_calls = 0;
	int i;

	rade_text_rx_clear(&rx);
	for (i = 0; i < NOISE_SYMBOLS; i++)
		if (rade_text_rx_symbol(&rx, noise(1), heard) && rade_text_is_callsign(heard))
			false_calls++;
	expect(false_calls == 0, "nobody is heard in noise alone");
	rade_text_rx_clear(&rx);
	for (i = 0; i < 4 * RADE_TEXT_BITS; i++)
		if (rade_text_rx_symbol(&rx, -1.0f, heard))
			false_calls++;
	expect(false_calls == 0, "nor in a signal that carries no text");
}

static void test_callsigns(void) {
	static const char *const good[] = { "W1AW", "KK4DAS", "2E0ABC", "3DA0RU", LONG_CALL, "W1AW/4" };
	static const char *const bad[] = { "", "HELLO", "1234", "K1", "W1AW/", "/W1AW", "W1AW 4" };
	int ok = 1;
	size_t i;

	for (i = 0; i < sizeof(good) / sizeof(good[0]); i++)
		ok &= rade_text_is_callsign(good[i]);
	for (i = 0; i < sizeof(bad) / sizeof(bad[0]); i++)
		ok &= !rade_text_is_callsign(bad[i]);
	expect(ok, "a callsign is known from what is not one");
}

int main(void) {
	struct rade_text_tx tx;

	printf("test_rade_text\n");
	srand(NOISE_SEED);
	expect(is_sent(SHORT_CALL, short_bits), SHORT_CALL " is sent as FreeDV sends it, over and over");
	expect(is_sent("kk4das", short_bits), "and so it is in small letters");
	expect(is_sent(LONG_CALL, long_bits), LONG_CALL " is, in two blocks");
	rade_text_tx_set(&tx, "");
	expect(rade_text_tx_next(&tx) == -1.0f && rade_text_tx_next(&tx) == -1.0f,
		"with no callsign the signal is as it was without any of this");
	test_every_start(SHORT_CALL, 1, 2 * RADE_TEXT_BITS);
	test_every_start(LONG_CALL, 2, 4 * RADE_TEXT_BITS);
	test_weak();
	expect(heard_after(SHORT_CALL, 0, WEAK_NOISE / 2, SLIP_AFTER + 4 * RADE_TEXT_BITS, SLIP_AFTER) > 0,
		"it is heard again after a symbol was lost");
	test_noise();
	test_callsigns();
	if (checks_failed) {
		printf("test_rade_text: %d FAILED\n", checks_failed);
		return EXIT_FAILURE;
	}
	printf("test_rade_text: all passed\n");
	return EXIT_SUCCESS;
}
