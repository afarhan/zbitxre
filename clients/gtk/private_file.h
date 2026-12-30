// SPDX-License-Identifier: GPL-3.0-or-later
//
// private_file.h — writes a file that only the owner's account can read.

#ifndef PRIVATE_FILE_H
#define PRIVATE_FILE_H

#include <glib.h>

// whether it was written; when it was not, the old file is as it was
int private_file_save(const char *path, const char *text, gsize length);

#endif
