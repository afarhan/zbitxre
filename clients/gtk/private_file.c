// SPDX-License-Identifier: GPL-3.0-or-later
//
// private_file.c — writes a file that only the owner's account can read, from
// the moment it is made. It is written beside its place, put on the disk and
// moved in, so that a power cut leaves the old one or the new.
//
// GLib's g_file_set_contents_full() does the same, but came with GLib 2.66. A
// zbitx is on Raspbian buster, which has 2.58, and there the window did not
// build: a zbitx's owner found it on 29 December 2026. The older
// g_file_set_contents() lets other accounts read the file, and one of these
// has a password in it.

#define _GNU_SOURCE // for TEMP_FAILURE_RETRY

#include <errno.h>
#include <fcntl.h>
#include <glib/gstdio.h>
#include <unistd.h>

#include "private_file.h"

#define ONLY_THE_OWNER 0600

static int write_all(int fd, const char *text, gsize length) {
	while (length > 0) {
		ssize_t written = TEMP_FAILURE_RETRY(write(fd, text, length));

		if (written <= 0)
			return 0;
		text += written;
		length -= (gsize)written;
	}
	return fsync(fd) == 0;
}

int private_file_save(const char *path, const char *text, gsize length) {
	char *beside = g_strconcat(path, ".XXXXXX", NULL);
	int fd = g_mkstemp_full(beside, O_WRONLY | O_CLOEXEC, ONLY_THE_OWNER);
	int is_saved = 0;

	if (fd >= 0) {
		is_saved = write_all(fd, text, length);
		if (close(fd) != 0)
			is_saved = 0;
		if (is_saved && g_rename(beside, path) != 0)
			is_saved = 0;
		if (!is_saved)
			g_unlink(beside);
	}
	g_free(beside);
	return is_saved;
}
