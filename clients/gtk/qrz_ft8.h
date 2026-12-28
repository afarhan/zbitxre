// SPDX-License-Identifier: GPL-3.0-or-later
//
// qrz_ft8.h — what FT8 logged, looked up on QRZ.com. See qrz_ft8.c.

#pragma once

void qrz_ft8_begin(void (*send)(const char *word, const char *rest));
void qrz_ft8_ask_the_radio(void);
int qrz_ft8_took(const char *name, const char *value);
int qrz_ft8_waiting(void);
