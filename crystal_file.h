// SPDX-License-Identifier: GPL-3.0-or-later
//
// crystal_file.h — [tcxo] cal in the radio's hw_settings.ini, read and
// changed. See crystal_file.c.

#pragma once

#include <stdint.h>

#define CRYSTAL_FILE_NONE 0

uint32_t crystal_file_read(const char *path);
int crystal_file_write(const char *path, const char *copy_path, uint32_t hz);
