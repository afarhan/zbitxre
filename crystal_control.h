// SPDX-License-Identifier: GPL-3.0-or-later
//
// crystal_control.h — the controls that check the radio's crystal and set
// it. See crystal_control.c.

#pragma once

int crystal_control_open(const char *settings_file);
void crystal_control_poll(long now_ms);
void crystal_control_close(void);
