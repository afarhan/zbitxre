// SPDX-License-Identifier: GPL-3.0-or-later
//
// crystal_check.h — the Si5351's crystal, measured against a carrier whose
// frequency is known. See crystal_check.c.

#pragma once

#include <stdint.h>

#include "carrier.h"

#define CRYSTAL_CHECK_REFERENCE_MIN_HZ 1000000u
#define CRYSTAL_CHECK_REFERENCE_MAX_HZ 30000000u

enum crystal_check_state {
	CRYSTAL_CHECK_IDLE,
	CRYSTAL_CHECK_LISTENING,
	CRYSTAL_CHECK_HEARD,
	CRYSTAL_CHECK_SPOILED,
};

struct crystal_check_result {
	struct carrier_result carrier;
	uint32_t crystal_now_hz;
	uint32_t crystal_hz;
	// how far the radio is off at the reference, plus when it reads high
	double error_hz;
	double error_ppm;
	// how fast the sound card's clock is, which has been allowed for
	int is_card_timed;
	double card_ppm;
};

int crystal_check_begin(uint32_t reference_hz);
void crystal_check_stop(void);
enum crystal_check_state crystal_check_state(void);
int crystal_check_seconds(void);
int crystal_check_finish(struct crystal_check_result *result);

// for core_sdr.c, a block at a time
void crystal_check_take(const int32_t *from_receiver, int frames, int is_transmitting);
