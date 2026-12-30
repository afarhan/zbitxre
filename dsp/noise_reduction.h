// SPDX-License-Identifier: GPL-3.0-or-later
//
// noise_reduction.h — steady noise turned down under a voice or CW.
// See noise_reduction.c.

#pragma once

#include <stdint.h>

#define NOISE_REDUCTION_MOST 10

int noise_reduction_open(void);
void noise_reduction_set(int amount);
void noise_reduction_restart(void);
void noise_reduction_after_a_gap(void);
void noise_reduction_block(int32_t *samples, double agc_gain);
