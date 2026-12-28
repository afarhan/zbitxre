// SPDX-License-Identifier: GPL-3.0-or-later
//
// qso_call.h — whose callsign the log's CALL has. See qso_call.c.

#pragma once

void qso_call_radio_lost(void);
void qso_call_written(const char *callsign);
void qso_call_chosen(const char *callsign, int hz);
void qso_call_entry_begun(void);
void qso_call_sent(int hz);
int qso_call_heard(const char *callsign, int hz);
