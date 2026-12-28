// SPDX-License-Identifier: GPL-3.0-or-later AND BSD-2-Clause
//
// rade_text.h — the callsign that goes with RADE version 2's speech. See
// rade_text.c.

#pragma once

#include <stdint.h>

// 56 bits of a block of the text, and 56 that let errors in it be put right
#define RADE_TEXT_PAYLOAD_BITS 56
#define RADE_TEXT_BITS 112
#define RADE_TEXT_BLOCK_CHARS 8
#define RADE_TEXT_BLOCKS_MOST 4
// the longest text, and the nought after it
#define RADE_TEXT_ROOM (RADE_TEXT_BLOCKS_MOST * RADE_TEXT_BLOCK_CHARS + 1)
#define RADE_TEXT_PERIOD_MOST (RADE_TEXT_BLOCKS_MOST * RADE_TEXT_BITS)
#define RADE_TEXT_SLIP_MOST 2
#define RADE_TEXT_SLIP_PLACES (2 * RADE_TEXT_SLIP_MOST + 1)

struct rade_text_tx {
	uint8_t bits[RADE_TEXT_BLOCKS_MOST][RADE_TEXT_BITS];
	// nought while there is no text
	int blocks;
	int block;
	int at;
};

struct rade_text_block {
	int index;
	int is_last;
	uint8_t chars[RADE_TEXT_BLOCK_CHARS];
};

// the copies of the text heard so far, added up over a cycle of so many
// blocks, and what is kept to notice that a symbol was lost or put in
struct rade_text_sum {
	float held[RADE_TEXT_PERIOD_MOST];
	int at;
	float agree[RADE_TEXT_SLIP_PLACES];
	float scale;
	int holdoff;
	int is_locked;
};

struct rade_text_rx {
	float latest[RADE_TEXT_BITS];
	int latest_at;
	long symbols;
	float recent[RADE_TEXT_SLIP_MOST];
	struct rade_text_sum sums[RADE_TEXT_BLOCKS_MOST];
	// how many blocks the sender's text has, nought until it is known
	int cycle_blocks;
	// the first window, tried at every turn of it
	float first[RADE_TEXT_BITS];
	int next_turn;
	int turns_found;
	struct rade_text_block found;
	// the text being put together
	uint8_t chars[RADE_TEXT_BLOCKS_MOST][RADE_TEXT_BLOCK_CHARS];
	int is_got[RADE_TEXT_BLOCKS_MOST];
	int blocks;
	int is_given;
};

void rade_text_tx_set(struct rade_text_tx *t, const char *text);
void rade_text_tx_begin(struct rade_text_tx *t);
float rade_text_tx_next(struct rade_text_tx *t);

void rade_text_rx_clear(struct rade_text_rx *r);
int rade_text_rx_symbol(struct rade_text_rx *r, float symbol, char text[RADE_TEXT_ROOM]);

int rade_text_is_callsign(const char *text);
