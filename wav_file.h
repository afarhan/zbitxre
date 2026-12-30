// SPDX-License-Identifier: GPL-3.0-or-later
//
// wav_file.h — sound written to and read from a WAV file. See wav_file.c.

#pragma once

#include <stdint.h>
#include <stdio.h>

struct wav_file {
	FILE *file;
	int rate_hz;
	int sample_bytes;
	long samples;
	long samples_read;
	int is_written;
};

int wav_create(struct wav_file *wav, const char *path, int rate_hz, int sample_bytes);
int wav_write(struct wav_file *wav, const int32_t *samples, int count);
int wav_settle(struct wav_file *wav);
int wav_open(struct wav_file *wav, const char *path);
int wav_read(struct wav_file *wav, int32_t *samples, int count);
int wav_close(struct wav_file *wav);
