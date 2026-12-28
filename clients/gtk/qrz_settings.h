// SPDX-License-Identifier: GPL-3.0-or-later
//
// qrz_settings.h — the owner's login at QRZ.com, kept. See qrz_settings.c.

#pragma once

#define QRZ_LOGIN_ROOM 64

struct qrz_login {
	// both empty while there is none
	char user[QRZ_LOGIN_ROOM];
	char password[QRZ_LOGIN_ROOM];
};

void qrz_settings_load(const char *path, struct qrz_login *login);
int qrz_settings_save(const char *path, const struct qrz_login *login);
int qrz_settings_forget(const char *path);
