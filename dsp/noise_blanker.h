// SPDX-License-Identifier: GPL-3.0-or-later
//
// noise_blanker.h — clicks taken out of what the receiver is given.
// See noise_blanker.c.

#pragma once

#include <stdint.h>

void noise_blanker_set(int is_wanted);
void noise_blanker_restart(void);
void noise_blanker_block(int32_t *samples);
