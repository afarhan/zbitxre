// SPDX-License-Identifier: GPL-3.0-or-later
//
// qrz.h — stations looked up on QRZ.com. See qrz.c.

#pragma once

#include "qrz_answer.h"

enum qrz_result {
	QRZ_FOUND,
	QRZ_NOT_FOUND,
	// there is no login, or QRZ would not have it: nothing more is asked until
	// there is another
	QRZ_NO_LOGIN,
	QRZ_REFUSED,
	// QRZ could not be reached, or would not say: it can be asked again later
	QRZ_FAILED,
};

// said is what to tell the operator, and empty for QRZ_FOUND
typedef void (*qrz_done_fn)(enum qrz_result result, const struct qrz_answer *answer,
	const char *said, void *data);

void qrz_begin(const char *settings_path, void (*login_changed)(void));
const char *qrz_user(void);
int qrz_has_login(void);
int qrz_set_login(const char *user, const char *password);
int qrz_forget_login(void);
void qrz_look_up(const char *callsign, qrz_done_fn done, void *data);
