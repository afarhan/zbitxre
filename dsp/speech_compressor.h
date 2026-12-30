// SPDX-License-Identifier: GPL-3.0-or-later
//
// speech_compressor.h — speech made stronger for SSB, with its peaks held.
// See speech_compressor.c.

#pragma once

#define SPEECH_COMPRESSOR_MOST 10

int speech_compressor_open(void);
void speech_compressor_set(int amount);
void speech_compressor_restart(void);
void speech_compressor_block(double *samples);
