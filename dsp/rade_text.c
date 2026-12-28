// SPDX-License-Identifier: GPL-3.0-or-later AND BSD-2-Clause
//
// rade_text.c — the callsign that goes with RADE version 2's speech, put in
// and taken out.
//
// WHERE IT COMES FROM
//
// It is Mooneer Salem's, of FreeDV, put into C on 28 December 2026 for
// KK4DAS from rade_text.cpp, ldpc_code.h and HRA_56_56.h of
// github.com/freedv/freedv-backend, at commit 01468cc. What goes on the air
// is his to the last bit, and the receiver makes the same decisions as his:
// tests/test_rade_text.c holds it to what his own code gave. His licence is
// at the end of this comment. docs/reporting-protocol.md there describes it
// at more length. Left out are his counts of errors, and a second hearing he
// can ask for before a text is believed, which freedv-gui does not use.
//
// HOW IT IS SENT
//
// With each frame of version 2's signal, 25 times a second, goes one number
// besides the speech, minus one or one: a bit. The text is made into blocks
// of 112 bits, and they are sent one after another, over and over, for as
// long as the over lasts. A callsign of up to eight characters is one block
// and comes round every four and a half seconds; the most is four blocks, for
// the likes of VE3/KG6AOV/MM.
//
// A block is 56 bits of payload and 56 more made from them by a low-density
// parity check code, spread out so that a fade does not take neighbours. The
// payload is a checksum of 8 bits, whether this is the last block, which
// block it is in 2 bits, and eight characters in 42 bits, as one number to
// the base of 38: nothing, the ten digits, the letters and the stroke.
//
// HOW IT IS HEARD
//
// Nothing says where a block begins. The last 112 symbols are tried as a
// block each time another comes, and once in 112 they are one. A block is
// believed if the code comes out right within ten rounds and the checksum
// too. Three things are done to have it sooner, or from a weaker signal:
//
// The first 112 symbols are tried at every turn of them, eight turns a
// symbol: a text of one block is all there already, begun in the middle. It
// is believed only if a single turn comes out right.
//
// The text comes round again and again, so the copies are added up, the older
// counting for less, and the sum is tried when the last 112 alone are not
// enough. How many blocks the text has is not known at first, so there is a
// sum for each number it may be.
//
// The receiver may lose a symbol or give one too many, and all that follow
// would be added in the wrong place. So it is watched whether what comes
// agrees better with what is held a place or two to either side, and if it
// clearly does the sum goes on from there.
//
// When the signal is lost the place in the text is lost with it, and
// rade_text_rx_clear() has to be called.
//
// On noise alone, his figures say, something false comes out about once an
// hour. Most of that is not like a callsign, and rade_text_is_callsign() asks
// what FreeDV Reporter's server asks of one.
//
// BSD 2-Clause License
//
// Copyright (c) 2026, Mooneer Salem
//
// Redistribution and use in source and binary forms, with or without
// modification, are permitted provided that the following conditions are met:
//
// 1. Redistributions of source code must retain the above copyright notice, this
//    list of conditions and the following disclaimer.
//
// 2. Redistributions in binary form must reproduce the above copyright notice,
//    this list of conditions and the following disclaimer in the documentation
//    and/or other materials provided with the distribution.
//
// THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS"
// AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
// IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE
// DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT HOLDER OR CONTRIBUTORS BE LIABLE
// FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL
// DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR
// SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER
// CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY,
// OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
// OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.

#include <ctype.h>
#include <limits.h>
#include <math.h>
#include <regex.h>
#include <string.h>

#include "rade_text.h"

#define CHECKS (RADE_TEXT_BITS - RADE_TEXT_PAYLOAD_BITS)
// the bits of the payload that each check takes in, besides its own bit of
// parity and the one before
#define CHECK_DATA_BITS 3
#define CHECK_BITS_MOST (CHECK_DATA_BITS + 2)
#define EDGES (CHECKS * CHECK_BITS_MOST - 1)
#define ROUNDS_MOST 10
#define LLR_MOST 10000.0f
#define LEAST_VARIANCE 1e-6f
#define SPREAD 37

// the payload
#define CRC_AT 0
#define CRC_BITS 8
#define CRC_POLYNOMIAL 0x1D
#define LAST_AT 8
#define INDEX_AT 9
#define INDEX_BITS 2
#define CHARS_AT 11
#define CHARS_BITS 42
#define CRC_LAST_FLAG 0x4

// the characters: nothing, 0 to 9, A to Z and the stroke
#define ALPHABET 38
#define CHAR_DIGITS 1
#define CHAR_LETTERS 11
#define CHAR_STROKE 37

#define TURNS_A_SYMBOL 8
#define COPIES_LEAST 2
#define SUM_DECAY 0.7f
#define SLIP_SHARE (1.0f / 32.0f)
#define SLIP_RATIO 0.4f
#define SLIP_LOCK 0.6f
#define SLIP_UNLOCK 0.1f
#define SLIP_CENTRE 0.5f
#define SLIP_HOLDOFF 64

#define CALLSIGN_FORM "^([A-Za-z0-9]+/)?[A-Za-z0-9]{1,3}[0-9][A-Za-z0-9]*[A-Za-z](/[A-Za-z0-9]+)?$"

static const uint8_t check_data[CHECKS][CHECK_DATA_BITS] = {
	{ 3, 13, 40 }, { 32, 45, 54 }, { 21, 38, 46 }, { 1, 26, 43 },
	{ 6, 42, 55 }, { 11, 21, 45 }, { 14, 18, 19 }, { 40, 44, 54 },
	{ 5, 15, 20 }, { 1, 22, 39 }, { 7, 30, 36 }, { 3, 51, 52 },
	{ 0, 2, 12 }, { 6, 7, 31 }, { 19, 50, 51 }, { 9, 12, 21 },
	{ 1, 30, 31 }, { 0, 10, 23 }, { 27, 30, 43 }, { 6, 35, 41 },
	{ 2, 10, 48 }, { 24, 27, 37 }, { 17, 29, 47 }, { 18, 20, 23 },
	{ 16, 37, 55 }, { 14, 25, 47 }, { 7, 41, 49 }, { 12, 28, 38 },
	{ 8, 22, 25 }, { 11, 32, 49 }, { 38, 44, 53 }, { 5, 18, 25 },
	{ 16, 27, 36 }, { 31, 39, 55 }, { 2, 9, 13 }, { 5, 22, 26 },
	{ 9, 40, 45 }, { 17, 24, 43 }, { 3, 28, 44 }, { 33, 35, 42 },
	{ 0, 28, 52 }, { 13, 48, 51 }, { 8, 37, 39 }, { 4, 10, 20 },
	{ 14, 29, 50 }, { 11, 41, 46 }, { 4, 15, 29 }, { 34, 36, 49 },
	{ 4, 48, 50 }, { 16, 34, 42 }, { 15, 17, 26 }, { 35, 46, 53 },
	{ 19, 23, 52 }, { 8, 24, 47 }, { 33, 53, 54 }, { 32, 33, 34 },
};

/* the code */

static void encode(const uint8_t payload[RADE_TEXT_PAYLOAD_BITS], uint8_t bits[RADE_TEXT_BITS]) {
	int sum;
	int i;
	int k;

	memcpy(bits, payload, RADE_TEXT_PAYLOAD_BITS);
	for (i = 0; i < CHECKS; i++) {
		sum = 0;
		for (k = 0; k < CHECK_DATA_BITS; k++)
			sum ^= payload[check_data[i][k]];
		if (i > 0)
			sum ^= bits[RADE_TEXT_PAYLOAD_BITS + i - 1];
		bits[RADE_TEXT_PAYLOAD_BITS + i] = (uint8_t)sum;
	}
}

// the bits that a check takes in, in order, and how many
static int check_bits(int check, int bits[CHECK_BITS_MOST]) {
	int count = 0;
	int k;

	for (k = 0; k < CHECK_DATA_BITS; k++)
		bits[count++] = check_data[check][k];
	if (check > 0)
		bits[count++] = RADE_TEXT_PAYLOAD_BITS + check - 1;
	bits[count++] = RADE_TEXT_PAYLOAD_BITS + check;
	return count;
}

static float held_within(float value, float most) {
	if (value > most)
		return most;
	if (value < -most)
		return -most;
	return value;
}

// log((1 + e^-x) / (1 - e^-x)), which is its own inverse
static float phi(float x) {
	double e;
	double y;

	if (x < 1e-10f)
		return LLR_MOST;
	e = exp(-(double)x);
	y = log((1.0 + e) / (1.0 - e));
	if (y > LLR_MOST)
		return LLR_MOST;
	if (y < 0)
		return 0;
	return (float)y;
}

// how sure each bit is, over nought for a 0 and under it for a 1; and
// whether anything is known at all
static int weigh(const float symbols[RADE_TEXT_BITS], float variance, float llr[RADE_TEXT_BITS]) {
	float mean = 0;
	float size;
	float share;
	int is_known = 0;
	int i;

	for (i = 0; i < RADE_TEXT_BITS; i++)
		mean += fabsf(symbols[i]);
	mean /= RADE_TEXT_BITS;
	if (!(mean > 0))
		return 0;
	for (i = 0; i < RADE_TEXT_BITS; i++) {
		size = fabsf(symbols[i]);
		share = size / mean;
		llr[i] = 2.0f * share * share;
		if (symbols[i] < 0)
			llr[i] = -llr[i];
		llr[i] /= variance;
		if (isnan(llr[i]))
			llr[i] = 0;
		llr[i] = held_within(llr[i], LLR_MOST);
		if (llr[i] != 0)
			is_known = 1;
	}
	return is_known;
}

// belief propagation: what each check says of each of its bits, and what the
// bits say back, round after round until every check comes out even
static int decode(const float symbols[RADE_TEXT_BITS], float variance, uint8_t bits[RADE_TEXT_BITS]) {
	float llr[RADE_TEXT_BITS];
	float total[RADE_TEXT_BITS];
	float to_check[EDGES];
	float to_bit[EDGES];
	float size[CHECK_BITS_MOST];
	int bit_of[EDGES];
	int first[CHECKS + 1];
	float sum;
	int is_odd;
	int is_even;
	int round;
	int e;
	int i;

	if (!weigh(symbols, variance, llr))
		return 0;
	first[0] = 0;
	for (i = 0; i < CHECKS; i++)
		first[i + 1] = first[i] + check_bits(i, bit_of + first[i]);
	for (e = 0; e < EDGES; e++)
		to_check[e] = llr[bit_of[e]];
	for (round = 0; round < ROUNDS_MOST; round++) {
		for (i = 0; i < CHECKS; i++) {
			sum = 0;
			is_odd = 0;
			for (e = first[i]; e < first[i + 1]; e++) {
				size[e - first[i]] = phi(fabsf(to_check[e]));
				sum += size[e - first[i]];
				is_odd ^= to_check[e] < 0;
			}
			for (e = first[i]; e < first[i + 1]; e++) {
				to_bit[e] = phi(sum - size[e - first[i]]);
				if (is_odd ^ (to_check[e] < 0))
					to_bit[e] = -to_bit[e];
			}
		}
		memcpy(total, llr, sizeof(total));
		for (e = 0; e < EDGES; e++)
			total[bit_of[e]] += to_bit[e];
		for (e = 0; e < EDGES; e++)
			to_check[e] = held_within(total[bit_of[e]] - to_bit[e], LLR_MOST);
		for (i = 0; i < RADE_TEXT_BITS; i++)
			bits[i] = total[i] < 0;
		is_even = 1;
		for (i = 0; i < CHECKS && is_even; i++) {
			is_odd = 0;
			for (e = first[i]; e < first[i + 1]; e++)
				is_odd ^= bits[bit_of[e]];
			is_even = !is_odd;
		}
		if (is_even)
			return 1;
	}
	return 0;
}

/* a block */

static uint8_t block_crc(const struct rade_text_block *b) {
	uint8_t bytes[1 + RADE_TEXT_BLOCK_CHARS];
	unsigned crc = 0;
	size_t i;
	int k;

	bytes[0] = (uint8_t)b->index;
	if (b->is_last)
		bytes[0] |= CRC_LAST_FLAG;
	memcpy(bytes + 1, b->chars, RADE_TEXT_BLOCK_CHARS);
	for (i = 0; i < sizeof(bytes); i++) {
		crc ^= bytes[i];
		for (k = 0; k < CHAR_BIT; k++) {
			crc <<= 1;
			if (crc & 0x100)
				crc ^= 0x100 | CRC_POLYNOMIAL;
		}
	}
	return (uint8_t)crc;
}

static void put_number(uint8_t *bits, int count, uint64_t number) {
	int i;

	for (i = 0; i < count; i++)
		bits[i] = (number >> i) & 1;
}

static uint64_t take_number(const uint8_t *bits, int count) {
	uint64_t number = 0;
	int i;

	for (i = 0; i < count; i++)
		number |= (uint64_t)bits[i] << i;
	return number;
}

static void block_to_bits(const struct rade_text_block *b, uint8_t sent[RADE_TEXT_BITS]) {
	uint8_t payload[RADE_TEXT_PAYLOAD_BITS];
	uint8_t bits[RADE_TEXT_BITS];
	uint64_t number = 0;
	int i;

	for (i = 0; i < RADE_TEXT_BLOCK_CHARS; i++)
		number = number * ALPHABET + b->chars[i];
	memset(payload, 0, sizeof(payload));
	put_number(payload + CRC_AT, CRC_BITS, block_crc(b));
	put_number(payload + LAST_AT, 1, b->is_last);
	put_number(payload + INDEX_AT, INDEX_BITS, b->index);
	put_number(payload + CHARS_AT, CHARS_BITS, number);
	encode(payload, bits);
	for (i = 0; i < RADE_TEXT_BITS; i++)
		sent[SPREAD * i % RADE_TEXT_BITS] = bits[i];
}

static float variance_of(const float window[RADE_TEXT_BITS]) {
	float mean = 0;
	float sum = 0;
	float gap;
	int i;

	for (i = 0; i < RADE_TEXT_BITS; i++)
		mean += fabsf(window[i]);
	mean /= RADE_TEXT_BITS;
	for (i = 0; i < RADE_TEXT_BITS; i++) {
		gap = fabsf(window[i]) - mean;
		sum += gap * gap;
	}
	sum /= RADE_TEXT_BITS - 1;
	if (sum < LEAST_VARIANCE)
		return LEAST_VARIANCE;
	return sum;
}

static int block_from_window(const float window[RADE_TEXT_BITS], struct rade_text_block *b) {
	float symbols[RADE_TEXT_BITS];
	uint8_t bits[RADE_TEXT_BITS];
	uint64_t number;
	int i;

	for (i = 0; i < RADE_TEXT_BITS; i++)
		symbols[i] = window[SPREAD * i % RADE_TEXT_BITS];
	if (!decode(symbols, variance_of(window), bits))
		return 0;
	b->is_last = bits[LAST_AT];
	b->index = (int)take_number(bits + INDEX_AT, INDEX_BITS);
	number = take_number(bits + CHARS_AT, CHARS_BITS);
	for (i = RADE_TEXT_BLOCK_CHARS - 1; i >= 0; i--) {
		b->chars[i] = (uint8_t)(number % ALPHABET);
		number /= ALPHABET;
	}
	return take_number(bits + CRC_AT, CRC_BITS) == block_crc(b);
}

/* sending */

// the character's number, or nought if the text cannot have it
static uint8_t char_to_number(char c) {
	if (c >= '0' && c <= '9')
		return (uint8_t)(c - '0' + CHAR_DIGITS);
	c = (char)toupper((unsigned char)c);
	if (c >= 'A' && c <= 'Z')
		return (uint8_t)(c - 'A' + CHAR_LETTERS);
	if (c == '/')
		return CHAR_STROKE;
	return 0;
}

static char number_to_char(uint8_t number) {
	if (number == CHAR_STROKE)
		return '/';
	if (number >= CHAR_LETTERS)
		return (char)('A' + number - CHAR_LETTERS);
	return (char)('0' + number - CHAR_DIGITS);
}

void rade_text_tx_set(struct rade_text_tx *t, const char *text) {
	uint8_t chars[RADE_TEXT_BLOCKS_MOST * RADE_TEXT_BLOCK_CHARS];
	struct rade_text_block b;
	int count = 0;
	int i;

	memset(t, 0, sizeof(*t));
	memset(chars, 0, sizeof(chars));
	for (i = 0; text[i] != 0 && count < (int)sizeof(chars); i++) {
		chars[count] = char_to_number(text[i]);
		if (chars[count] != 0)
			count++;
	}
	t->blocks = (count + RADE_TEXT_BLOCK_CHARS - 1) / RADE_TEXT_BLOCK_CHARS;
	for (i = 0; i < t->blocks; i++) {
		b.index = i;
		b.is_last = i == t->blocks - 1;
		memcpy(b.chars, chars + i * RADE_TEXT_BLOCK_CHARS, RADE_TEXT_BLOCK_CHARS);
		block_to_bits(&b, t->bits[i]);
	}
}

void rade_text_tx_begin(struct rade_text_tx *t) {
	t->block = 0;
	t->at = 0;
}

// what goes with the next frame; with no text, what version 2 sends by itself
float rade_text_tx_next(struct rade_text_tx *t) {
	int bit;

	if (t->blocks == 0)
		return -1.0f;
	bit = t->bits[t->block][t->at];
	t->at++;
	if (t->at == RADE_TEXT_BITS) {
		t->at = 0;
		t->block = (t->block + 1) % t->blocks;
	}
	if (bit)
		return -1.0f;
	return 1.0f;
}

/* receiving */

void rade_text_rx_clear(struct rade_text_rx *r) {
	memset(r, 0, sizeof(*r));
	r->next_turn = RADE_TEXT_BITS;
}

// a sum over so many blocks is of use once it holds two copies, and if the
// text, when its length is known, fits it a whole number of times
static int is_sum_in_use(const struct rade_text_rx *r, int blocks) {
	if (r->symbols < (long)COPIES_LEAST * blocks * RADE_TEXT_BITS)
		return 0;
	return r->cycle_blocks == 0 || blocks % r->cycle_blocks == 0;
}

static void note_agreement(const struct rade_text_rx *r, struct rade_text_sum *s, int period,
		float symbol) {
	float held;
	int d;

	for (d = -RADE_TEXT_SLIP_MOST; d <= RADE_TEXT_SLIP_MOST; d++) {
		held = s->held[(s->at + d + period) % period];
		// those behind have been added to already: what they held before
		if (d < 0)
			held = (held - r->recent[-d - 1]) * (1.0f / SUM_DECAY);
		s->agree[d + RADE_TEXT_SLIP_MOST] += SLIP_SHARE
			* (symbol * held - s->agree[d + RADE_TEXT_SLIP_MOST]);
		if (d == 0)
			s->scale += SLIP_SHARE * (fabsf(symbol * held) - s->scale);
	}
}

static void move_sum(struct rade_text_sum *s, int period, int by) {
	float moved[RADE_TEXT_SLIP_PLACES];
	int i;

	for (i = 0; i < RADE_TEXT_SLIP_PLACES; i++) {
		moved[i] = 0;
		if (i + by >= 0 && i + by < RADE_TEXT_SLIP_PLACES)
			moved[i] = s->agree[i + by];
	}
	memcpy(s->agree, moved, sizeof(moved));
	s->at = (s->at + by + period) % period;
	s->holdoff = SLIP_HOLDOFF;
}

static void follow_slips(struct rade_text_rx *r, int blocks, float symbol) {
	struct rade_text_sum *s = &r->sums[blocks - 1];
	int period = blocks * RADE_TEXT_BITS;
	int best = RADE_TEXT_SLIP_MOST;
	float centre;
	int i;

	if (!is_sum_in_use(r, blocks))
		return;
	if (r->symbols == (long)COPIES_LEAST * period)
		s->holdoff = SLIP_HOLDOFF;
	note_agreement(r, s, period, symbol);
	if (s->holdoff > 0) {
		s->holdoff--;
		return;
	}
	centre = s->agree[RADE_TEXT_SLIP_MOST];
	if (centre >= SLIP_LOCK * s->scale)
		s->is_locked = 1;
	if (!s->is_locked)
		return;
	for (i = 0; i < RADE_TEXT_SLIP_PLACES; i++)
		if (s->agree[i] > s->agree[best])
			best = i;
	if (s->agree[best] < SLIP_RATIO * s->scale) {
		// nothing agrees any more: it is another text, and not a slip
		if (centre < SLIP_UNLOCK * s->scale)
			s->is_locked = 0;
		return;
	}
	if (best != RADE_TEXT_SLIP_MOST && centre <= SLIP_CENTRE * s->agree[best])
		move_sum(s, period, best - RADE_TEXT_SLIP_MOST);
}

static void add_to_sums(struct rade_text_rx *r, float symbol) {
	struct rade_text_sum *s;
	int blocks;
	int i;

	for (blocks = 1; blocks <= RADE_TEXT_BLOCKS_MOST; blocks++) {
		s = &r->sums[blocks - 1];
		follow_slips(r, blocks, symbol);
		s->held[s->at] = SUM_DECAY * s->held[s->at] + symbol;
		s->at = (s->at + 1) % (blocks * RADE_TEXT_BITS);
	}
	for (i = RADE_TEXT_SLIP_MOST - 1; i > 0; i--)
		r->recent[i] = r->recent[i - 1];
	r->recent[0] = symbol;
}

static int block_from_sums(const struct rade_text_rx *r, struct rade_text_block *b) {
	float window[RADE_TEXT_BITS];
	const struct rade_text_sum *s;
	int blocks;
	int period;
	int i;

	for (blocks = 1; blocks <= RADE_TEXT_BLOCKS_MOST; blocks++) {
		if (!is_sum_in_use(r, blocks))
			continue;
		s = &r->sums[blocks - 1];
		period = blocks * RADE_TEXT_BITS;
		for (i = 0; i < RADE_TEXT_BITS; i++)
			window[i] = s->held[(s->at - RADE_TEXT_BITS + period + i) % period];
		if (block_from_window(window, b))
			return 1;
	}
	return 0;
}

// a block is put with the others of its text, the first beginning it afresh;
// when all are there the text is given, once each time round
static int take_block(struct rade_text_rx *r, const struct rade_text_block *b,
		char text[RADE_TEXT_ROOM]) {
	int count = 0;
	int i;
	int k;

	if (b->index == 0) {
		memset(r->is_got, 0, sizeof(r->is_got));
		r->blocks = 0;
		r->is_given = 0;
	}
	memcpy(r->chars[b->index], b->chars, RADE_TEXT_BLOCK_CHARS);
	r->is_got[b->index] = 1;
	if (b->is_last) {
		r->blocks = b->index + 1;
		r->cycle_blocks = b->index + 1;
	}
	if (r->blocks == 0 || r->is_given)
		return 0;
	for (i = 0; i < r->blocks; i++)
		if (!r->is_got[i])
			return 0;
	r->is_given = 1;
	for (i = 0; i < r->blocks; i++)
		for (k = 0; k < RADE_TEXT_BLOCK_CHARS; k++) {
			if (r->chars[i][k] == 0) {
				text[count] = 0;
				return 1;
			}
			text[count++] = number_to_char(r->chars[i][k]);
		}
	text[count] = 0;
	return 1;
}

// the next few turns of the first window; true when the last has been tried
// and a single one was a block
static int try_turns(struct rade_text_rx *r) {
	float window[RADE_TEXT_BITS];
	struct rade_text_block b;
	int tried;
	int i;

	for (tried = 0; tried < TURNS_A_SYMBOL && r->next_turn < RADE_TEXT_BITS; tried++) {
		for (i = 0; i < RADE_TEXT_BITS; i++)
			window[i] = r->first[(i + r->next_turn) % RADE_TEXT_BITS];
		if (block_from_window(window, &b)) {
			r->turns_found++;
			r->found = b;
		}
		r->next_turn++;
	}
	return r->next_turn == RADE_TEXT_BITS && r->turns_found == 1;
}

// one symbol from the receiver, and whether it completed a text
int rade_text_rx_symbol(struct rade_text_rx *r, float symbol, char text[RADE_TEXT_ROOM]) {
	float window[RADE_TEXT_BITS];
	struct rade_text_block b;
	int i;

	add_to_sums(r, symbol);
	r->latest[r->latest_at] = symbol;
	r->latest_at = (r->latest_at + 1) % RADE_TEXT_BITS;
	if (r->symbols < LONG_MAX)
		r->symbols++;
	if (r->symbols < RADE_TEXT_BITS)
		return 0;
	for (i = 0; i < RADE_TEXT_BITS; i++)
		window[i] = r->latest[(r->latest_at + i) % RADE_TEXT_BITS];
	if (r->symbols == RADE_TEXT_BITS) {
		memcpy(r->first, window, sizeof(window));
		r->next_turn = 0;
		r->turns_found = 0;
	}
	if (block_from_window(window, &b) || block_from_sums(r, &b)) {
		r->next_turn = RADE_TEXT_BITS;
		return take_block(r, &b, text);
	}
	if (r->next_turn < RADE_TEXT_BITS && try_turns(r))
		return take_block(r, &r->found, text);
	return 0;
}

int rade_text_is_callsign(const char *text) {
	regex_t form;
	int is_one;

	if (regcomp(&form, CALLSIGN_FORM, REG_EXTENDED | REG_NOSUB) != 0)
		return 0;
	is_one = regexec(&form, text, 0, NULL, 0) == 0;
	regfree(&form);
	return is_one;
}
