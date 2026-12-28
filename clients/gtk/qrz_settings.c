// SPDX-License-Identifier: GPL-3.0-or-later
//
// qrz_settings.c — the owner's login at QRZ.com, kept in a file of its own,
// ~/.config/zbitx/qrz.ini:
//
//     [qrz]
//     user=W1AW
//     password=...
//
// It is the window's and never a control of the radio, since the radio tells
// every client its controls, and my.sbitx.net as well.
//
// The password is there as it was typed: QRZ is to be given it, so it cannot be
// kept in a form that only checks it. The file can be read by the owner's
// account alone, from the moment it is made, but by anyone who has that
// account, or the disk.
//
// A file that cannot be read, or has one of the two without the other, is the
// same as no login. It is written beside its place, put on the disk and moved
// in, so that a power cut leaves the old one or the new.

#include <errno.h>
#include <glib.h>
#include <glib/gstdio.h>
#include <string.h>

#include "qrz_settings.h"

#define GROUP "qrz"
#define USER "user"
#define PASSWORD "password"
#define ONLY_THE_OWNER 0600
#define ONLY_THE_OWNERS_FOLDER 0700

static void read_text(GKeyFile *file, const char *key, char *to) {
	char *text = g_key_file_get_string(file, GROUP, key, NULL);

	if (text == NULL)
		return;
	if (strlen(text) < QRZ_LOGIN_ROOM)
		g_strlcpy(to, text, QRZ_LOGIN_ROOM);
	g_free(text);
}

void qrz_settings_load(const char *path, struct qrz_login *login) {
	GKeyFile *file = g_key_file_new();

	memset(login, 0, sizeof(*login));
	if (g_key_file_load_from_file(file, path, G_KEY_FILE_NONE, NULL)) {
		read_text(file, USER, login->user);
		read_text(file, PASSWORD, login->password);
	}
	if (login->user[0] == 0 || login->password[0] == 0)
		memset(login, 0, sizeof(*login));
	g_key_file_free(file);
}

int qrz_settings_save(const char *path, const struct qrz_login *login) {
	GKeyFile *file = g_key_file_new();
	char *folder = g_path_get_dirname(path);
	char *text;
	gsize length;
	int is_saved;

	g_key_file_set_string(file, GROUP, USER, login->user);
	g_key_file_set_string(file, GROUP, PASSWORD, login->password);
	text = g_key_file_to_data(file, &length, NULL);
	g_mkdir_with_parents(folder, ONLY_THE_OWNERS_FOLDER);
	is_saved = g_file_set_contents_full(path, text, (gssize)length,
		G_FILE_SET_CONTENTS_CONSISTENT, ONLY_THE_OWNER, NULL);
	g_free(text);
	g_free(folder);
	g_key_file_free(file);
	return is_saved;
}

// whether there is now no file
int qrz_settings_forget(const char *path) {
	return g_unlink(path) == 0 || errno == ENOENT;
}
