// SPDX-License-Identifier: GPL-3.0-or-later
//
// card_clock.h — how fast the sound card's clock really runs. See
// card_clock.c.

#pragma once

#include <stdint.h>

void card_clock_begin(void);
void card_clock_take(int64_t now_us, int frames);
int card_clock_measure(double *fast_ppm);
