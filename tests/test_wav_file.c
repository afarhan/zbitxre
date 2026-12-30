// SPDX-License-Identifier: GPL-3.0-or-later
//
// test_wav_file.c — sound written to a WAV file and read back, whole and cut
// off. It needs no radio.

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "wav_file.h"

#define RATE_HZ 16000
#define COUNT 5000
#define HEADER_BYTES 44

static int checks_failed;
static int32_t written[COUNT];
static int32_t taken[COUNT * 2];

static void expect(int ok, const char *what) {
	if (ok) {
		printf("  ok      %s\n", what);
		return;
	}
	printf("  FAILED  %s\n", what);
	checks_failed++;
}

static void there_and_back(const char *path, int bytes, int32_t most) {
	struct wav_file wav;
	int got;
	int i;

	for (i = 0; i < COUNT; i++)
		written[i] = (int32_t)((int64_t)most * (i - COUNT / 2) / (COUNT / 2));
	expect(wav_create(&wav, path, RATE_HZ, bytes) == 0, "a file is begun");
	expect(wav_write(&wav, written, COUNT) == 0 && wav_close(&wav) == 0, "and finished");
	expect(wav_open(&wav, path) == 0, "it opens");
	expect(wav.rate_hz == RATE_HZ && wav.sample_bytes == bytes && wav.samples == COUNT,
		"its rate, width and length are as written");
	got = wav_read(&wav, taken, COUNT * 2);
	expect(got == COUNT && !memcmp(written, taken, sizeof(written)),
		"every sample is as written, those below nought too");
	wav_close(&wav);
}

int main(void) {
	char path[] = "/tmp/zbitxre_wav_XXXXXX";
	struct wav_file wav;
	int32_t loud[2] = { 100000, -100000 };
	FILE *file;

	close(mkstemp(path));
	printf("16 bits\n");
	there_and_back(path, 2, 32767);
	printf("24 bits\n");
	there_and_back(path, 3, 8388607);

	printf("a sample too large\n");
	wav_create(&wav, path, RATE_HZ, 2);
	wav_write(&wav, loud, 2);
	wav_close(&wav);
	wav_open(&wav, path);
	wav_read(&wav, taken, 2);
	wav_close(&wav);
	expect(taken[0] == 32767 && taken[1] == -32767, "is held to the most there can be");

	printf("a file cut off by the power\n");
	wav_create(&wav, path, RATE_HZ, 2);
	wav_write(&wav, written, COUNT);
	wav_settle(&wav);
	wav_write(&wav, written, COUNT / 2);
	// as the power would leave it: what came after was never finished
	fclose(wav.file);
	expect(wav_open(&wav, path) == 0 && wav.samples == COUNT,
		"is good up to where it was last settled");
	wav_close(&wav);
	expect(truncate(path, HEADER_BYTES + 200) == 0 && wav_open(&wav, path) == 0
		&& wav.samples == 100, "and one shorter than its header says is as long as it is");
	wav_close(&wav);
	wav_create(&wav, path, RATE_HZ, 2);
	wav_write(&wav, written, COUNT);
	fclose(wav.file);
	expect(wav_open(&wav, path) == 0 && wav.samples == COUNT,
		"and one never settled is all that is there");
	wav_close(&wav);

	printf("what is not a WAV file\n");
	file = fopen(path, "wb");
	fputs("not sound at all, but long enough to have a header", file);
	fclose(file);
	expect(wav_open(&wav, path) < 0, "is refused");
	expect(wav_open(&wav, "/nowhere/at/all.wav") < 0, "and so is one that is not there");
	unlink(path);

	if (checks_failed) {
		printf("%d checks failed\n", checks_failed);
		return 1;
	}
	printf("all checks passed\n");
	return 0;
}
