// SPDX-License-Identifier: GPL-3.0-or-later
//
// wav_file.c — sound written to and read from a WAV file: one channel of
// 16-bit or 24-bit samples.
//
// A sample is given and taken as an int32_t that holds the number the file
// has: up to 32767 either way in a file of two bytes to a sample, 8388607 in
// one of three. One that is larger is held to that.
//
// THE HEADER IS KEPT UP TO DATE
//
// A WAV file says at its start how long it is, which is not known until it
// is finished. wav_settle() writes the length so far into the header and
// hands everything to the system, and the recorder calls it every few
// seconds, so that a recording cut off by the power is a good file up to
// there. wav_close() does the same at the end. sbitx wrote a length of
// 0xffffffff and left it so, which some players refuse.
//
// WHAT IS READ
//
// The files this writes, and others of one channel in 16 or 24 bits whose
// chunks come in any order. The length is the header's or what the file has,
// whichever is less. A header that says nothing, from a file cut off before
// it was first settled, is taken to mean all that is there.

#include <string.h>
#include <unistd.h>

#include "wav_file.h"

#define HEADER_BYTES 44
#define CHUNK_NAME_BYTES 4
#define CHUNK_HEADER_BYTES 8
#define RIFF_HEADER_BYTES 12
#define FORMAT_BYTES 16
#define FORMAT_PCM 1
#define ONE_CHANNEL 1
#define BITS_A_BYTE 8
#define BYTE_MASK 0xff
#define TWO_BYTES 2
#define THREE_BYTES 3
#define SAMPLES_AT_ONCE 1024
#define LEFT_OVER_BITS(bytes) (32 - BITS_A_BYTE * (bytes))

static void put_number(uint8_t *at, uint32_t number, int bytes) {
	int i;

	for (i = 0; i < bytes; i++)
		at[i] = (uint8_t)(number >> (BITS_A_BYTE * i) & BYTE_MASK);
}

static uint32_t number_at(const uint8_t *at, int bytes) {
	uint32_t number = 0;
	int i;

	for (i = 0; i < bytes; i++)
		number |= (uint32_t)at[i] << (BITS_A_BYTE * i);
	return number;
}

static int write_header(struct wav_file *wav) {
	uint8_t header[HEADER_BYTES];
	uint32_t data_bytes = (uint32_t)(wav->samples * wav->sample_bytes);

	memcpy(header, "RIFF", CHUNK_NAME_BYTES);
	put_number(header + 4, HEADER_BYTES - CHUNK_HEADER_BYTES + data_bytes, 4);
	memcpy(header + 8, "WAVEfmt ", 8);
	put_number(header + 16, FORMAT_BYTES, 4);
	put_number(header + 20, FORMAT_PCM, 2);
	put_number(header + 22, ONE_CHANNEL, 2);
	put_number(header + 24, (uint32_t)wav->rate_hz, 4);
	put_number(header + 28, (uint32_t)(wav->rate_hz * wav->sample_bytes), 4);
	put_number(header + 32, (uint32_t)wav->sample_bytes, 2);
	put_number(header + 34, (uint32_t)(wav->sample_bytes * BITS_A_BYTE), 2);
	memcpy(header + 36, "data", CHUNK_NAME_BYTES);
	put_number(header + 40, data_bytes, 4);
	if (fseek(wav->file, 0, SEEK_SET) < 0)
		return -1;
	if (fwrite(header, 1, HEADER_BYTES, wav->file) != HEADER_BYTES)
		return -1;
	return fseek(wav->file, 0, SEEK_END);
}

int wav_create(struct wav_file *wav, const char *path, int rate_hz, int sample_bytes) {
	memset(wav, 0, sizeof(*wav));
	if (sample_bytes != TWO_BYTES && sample_bytes != THREE_BYTES)
		return -1;
	wav->rate_hz = rate_hz;
	wav->sample_bytes = sample_bytes;
	wav->is_written = 1;
	wav->file = fopen(path, "wb");
	if (wav->file == NULL)
		return -1;
	if (write_header(wav) < 0) {
		fclose(wav->file);
		wav->file = NULL;
		return -1;
	}
	return 0;
}

int wav_write(struct wav_file *wav, const int32_t *samples, int count) {
	uint8_t bytes[SAMPLES_AT_ONCE * THREE_BYTES];
	int32_t most = (1 << (wav->sample_bytes * BITS_A_BYTE - 1)) - 1;
	int32_t sample;
	int now;
	int i;

	while (count > 0) {
		now = count;
		if (now > SAMPLES_AT_ONCE)
			now = SAMPLES_AT_ONCE;
		for (i = 0; i < now; i++) {
			sample = samples[i];
			if (sample > most)
				sample = most;
			if (sample < -most)
				sample = -most;
			put_number(bytes + i * wav->sample_bytes, (uint32_t)sample, wav->sample_bytes);
		}
		if (fwrite(bytes, wav->sample_bytes, now, wav->file) != (size_t)now)
			return -1;
		wav->samples += now;
		samples += now;
		count -= now;
	}
	return 0;
}

int wav_settle(struct wav_file *wav) {
	if (write_header(wav) < 0 || fflush(wav->file) != 0)
		return -1;
	return fdatasync(fileno(wav->file));
}

int wav_open(struct wav_file *wav, const char *path) {
	uint8_t header[RIFF_HEADER_BYTES];
	uint8_t format[FORMAT_BYTES];
	uint32_t bytes;
	long data_at;
	long bytes_there;

	memset(wav, 0, sizeof(*wav));
	wav->file = fopen(path, "rb");
	if (wav->file == NULL)
		return -1;
	if (fread(header, 1, RIFF_HEADER_BYTES, wav->file) != RIFF_HEADER_BYTES
			|| memcmp(header, "RIFF", CHUNK_NAME_BYTES)
			|| memcmp(header + CHUNK_HEADER_BYTES, "WAVE", CHUNK_NAME_BYTES))
		goto not_ours;
	while (fread(header, 1, CHUNK_HEADER_BYTES, wav->file) == CHUNK_HEADER_BYTES) {
		bytes = number_at(header + CHUNK_NAME_BYTES, 4);
		if (!memcmp(header, "data", CHUNK_NAME_BYTES)) {
			if (wav->sample_bytes == 0)
				goto not_ours;
			data_at = ftell(wav->file);
			fseek(wav->file, 0, SEEK_END);
			bytes_there = ftell(wav->file) - data_at;
			if (bytes != 0 && (long)bytes < bytes_there)
				bytes_there = (long)bytes;
			wav->samples = bytes_there / wav->sample_bytes;
			fseek(wav->file, data_at, SEEK_SET);
			return 0;
		}
		if (!memcmp(header, "fmt ", CHUNK_NAME_BYTES)) {
			if (bytes < FORMAT_BYTES
					|| fread(format, 1, FORMAT_BYTES, wav->file) != FORMAT_BYTES)
				goto not_ours;
			bytes -= FORMAT_BYTES;
			wav->rate_hz = (int)number_at(format + 4, 4);
			wav->sample_bytes = (int)number_at(format + 14, 2) / BITS_A_BYTE;
			if (number_at(format, 2) != FORMAT_PCM || number_at(format + 2, 2) != ONE_CHANNEL
					|| (wav->sample_bytes != TWO_BYTES && wav->sample_bytes != THREE_BYTES))
				goto not_ours;
		}
		// a chunk of an odd length has a byte after it to make it even
		if (fseek(wav->file, (long)bytes + (bytes & 1), SEEK_CUR) < 0)
			goto not_ours;
	}
not_ours:
	fclose(wav->file);
	wav->file = NULL;
	return -1;
}

// how many samples were read: fewer than were asked for at the end
int wav_read(struct wav_file *wav, int32_t *samples, int count) {
	uint8_t bytes[SAMPLES_AT_ONCE * THREE_BYTES];
	int left_over = LEFT_OVER_BITS(wav->sample_bytes);
	int done = 0;
	int now;
	int got;
	int i;

	while (done < count && wav->samples_read < wav->samples) {
		now = count - done;
		if (now > SAMPLES_AT_ONCE)
			now = SAMPLES_AT_ONCE;
		if (now > wav->samples - wav->samples_read)
			now = (int)(wav->samples - wav->samples_read);
		got = (int)fread(bytes, wav->sample_bytes, now, wav->file);
		for (i = 0; i < got; i++)
			samples[done + i] = (int32_t)(number_at(bytes + i * wav->sample_bytes,
				wav->sample_bytes) << left_over) >> left_over;
		done += got;
		wav->samples_read += got;
		if (got < now)
			break;
	}
	return done;
}

// a file that was written has its header brought up to date first
int wav_close(struct wav_file *wav) {
	int result = 0;

	if (wav->file == NULL)
		return 0;
	if (wav->is_written && wav_settle(wav) < 0)
		result = -1;
	if (fclose(wav->file) != 0)
		result = -1;
	wav->file = NULL;
	return result;
}
