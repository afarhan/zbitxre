// SPDX-License-Identifier: GPL-3.0-or-later
//
// freedv_calling.h — where FreeDV's stations call. See freedv_calling.c.

#pragma once

int freedv_calling_bands(void);
const char *freedv_calling_band(int band);
int freedv_calling_is_on(int band, int hz, int is_rade1);
int freedv_calling_shown(int band, int hz, int is_rade1);
int freedv_calling_next(int band, int hz, int is_rade1);
