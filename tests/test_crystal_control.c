// SPDX-License-Identifier: GPL-3.0-or-later
//
// test_crystal_control.c — FREQ CAL's controls: that the radio goes to the
// carrier and comes back, that what was measured is put in the file and in
// use, that it can be undone, and that what should be refused is.
//
// It needs no radio; it is built with tests/hw_stand_ins.c. The radio's file
// is one written for the occasion in build/, and it is looked at byte for
// byte, since everything in it but the crystal has to stay as it was.
//
// The test then opens the radio's file again, as a restart would, to see
// that the crystal set is the one read.

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "audio.h"
#include "control.h"
#include "crystal_control.h"
#include "crystal_file.h"
#include "hw_stand_ins.h"
#include "radio.h"
#include "sdr.h"
#include "si5351.h"

#define FILE_PATH "build/test_crystal.ini"
#define COPY_PATH FILE_PATH ".before_cal"
#define FILE_ROOM 1000
#define BLOCKS_AT_MOST 7000
#define MS_PER_BLOCK 11
#define ELEVEN_MINUTES_MS (11 * 60 * 1000L)
#define CARRIER_LEVEL 1e7

#define FILE_BEGINS "radio=sbitxv3\r\n[general]\nbfo_freq=40035000\n\n[tx_band_1]\n" \
	"f_start=3500000\nscale=0.00035\ncal=7\n\n[tcxo]\n# measured\n"
#define FILE_ENDS "\n[last]\nx = 1"

static long now_ms;
static double phase;
static int checks_failed;
static char why[CONTROL_WHY_MAX];

static void expect(int ok, const char *what) {
	if (ok) {
		printf("  ok      %s\n", what);
		return;
	}
	printf("  FAILED  %s (%s; %s; %s)\n", what, control_get("CAL_STATUS"),
		control_get("CAL_CRYSTAL"), why);
	checks_failed++;
}

static int set(const char *name, const char *value) {
	why[0] = 0;
	return control_set(name, value, ORIGIN_NONE, why, sizeof(why));
}

static int ask(const char *what) {
	return set("CAL_DO", what);
}

static int is_said(const char *name, const char *begins) {
	return !strncmp(control_get(name), begins, strlen(begins));
}

static int ends_in(const char *name, const char *ending) {
	const char *value = control_get(name);
	size_t length = strlen(value);

	return length >= strlen(ending) && !strcmp(value + length - strlen(ending), ending);
}

static void write_file(const char *path, const char *text) {
	FILE *file = fopen(path, "w");

	fputs(text, file);
	fclose(file);
}

static int file_is(const char *path, const char *text) {
	char found[FILE_ROOM] = "";
	FILE *file = fopen(path, "r");
	size_t length;

	if (file == NULL)
		return 0;
	length = fread(found, 1, sizeof(found) - 1, file);
	found[length] = 0;
	fclose(file);
	return !strcmp(found, text);
}

static void hand_over_a_block(double at_hz) {
	static int32_t receiver[AUDIO_BLOCK_FRAMES];
	static int32_t microphone[AUDIO_BLOCK_FRAMES];
	static int32_t speaker[AUDIO_BLOCK_FRAMES];
	static int32_t transmitter[AUDIO_BLOCK_FRAMES];
	struct audio_block block = { receiver, microphone, speaker, transmitter,
		AUDIO_BLOCK_FRAMES };
	int i;

	for (i = 0; i < AUDIO_BLOCK_FRAMES; i++) {
		phase = fmod(phase + 2 * M_PI * at_hz / AUDIO_RATE_HZ, 2 * M_PI);
		receiver[i] = (int32_t)(CARRIER_LEVEL * cos(phase));
	}
	hw_stand_in_block(&block);
	now_ms += MS_PER_BLOCK;
	crystal_control_poll(now_ms);
}

static void run(double carrier_hz, double crystal_hz, int blocks) {
	double at_hz = hw_stand_in_heard_at(carrier_hz, crystal_hz);
	int i;

	for (i = 0; i < blocks; i++)
		hand_over_a_block(at_hz);
}

static void test_at_10_mhz(double carrier_hz, double crystal_hz) {
	double at_hz;
	int i;

	ask("TEST 10000000");
	at_hz = hw_stand_in_heard_at(carrier_hz, crystal_hz);
	for (i = 0; i < BLOCKS_AT_MOST && is_said("CAL_STATUS", "LISTENING"); i++)
		hand_over_a_block(at_hz);
}

static void check_the_file(void) {
	write_file(FILE_PATH, "radio=zbitx\n[tcxo]\nother=1");
	unlink(COPY_PATH);
	expect(crystal_file_read(FILE_PATH) == CRYSTAL_FILE_NONE, "a file without a cal has none");
	expect(crystal_file_write(FILE_PATH, COPY_PATH, 25000001) == 0
			&& file_is(FILE_PATH, "radio=zbitx\n[tcxo]\ncal=25000001\nother=1"),
		"it is given one, under its [tcxo]");
	expect(file_is(COPY_PATH, "radio=zbitx\n[tcxo]\nother=1"), "and the copy is as it was");
	write_file(FILE_PATH, "radio=zbitx");
	expect(crystal_file_write(FILE_PATH, COPY_PATH, 25000001) == 0
			&& file_is(FILE_PATH, "radio=zbitx\n\n[tcxo]\ncal=25000001\n")
			&& crystal_file_read(FILE_PATH) == 25000001,
		"one with no [tcxo] is given that too");
	write_file(FILE_PATH, "[tcxo]\r\n cal = 25000869 \r\n[x]\r\ncal=5\r\n");
	expect(crystal_file_write(FILE_PATH, COPY_PATH, 24999999) == 0
			&& file_is(FILE_PATH, "[tcxo]\r\n cal = 24999999 \r\n[x]\r\ncal=5\r\n"),
		"a line's own spaces and ends stay, and a cal elsewhere is not touched");
	expect(crystal_file_write(FILE_PATH, "build/nowhere/copy", 25000001) < 0
			&& crystal_file_read(FILE_PATH) == 24999999,
		"if the copy cannot be made, the file is left as it was");
	expect(crystal_file_write("build/nowhere/file", COPY_PATH, 25000001) < 0,
		"a file that is not there is not made");
}

static void check_lending(void) {
	uint32_t was_at;

	set("FREQ", "7030000");
	set("MODE", "CW");
	was_at = oscillator_frequency();
	expect(ask("TEST 10000000") == 0 && oscillator_frequency() != was_at,
		"TEST puts the radio on the carrier");
	expect(is_said("FREQ", "7030000") && is_said("MODE", "CW") && is_said("BAND", "40M"),
		"and leaves the operator's frequency, mode and band as they are");
	expect(set("TX", "ON") < 0 && is_said("TX", "OFF"), "it does not transmit meanwhile");
	run(10000000, 25000869, 300);
	expect(is_said("CAL_STATUS", "LISTENING 10000000 2"), "it says how far it is");
	expect(ask("STOP") == 0 && is_said("CAL_STATUS", "IDLE") && set("TX", "ON") < 0,
		"stopped, it still does not transmit");
	ask("CLOSE");
	expect(oscillator_frequency() == was_at, "CLOSE puts it back where it was");
	expect(set("TX", "ON") == 0 && ask("TEST 10000000") < 0 && ask("PREVIOUS") < 0,
		"and it transmits again, and then nothing is tested or set");
	set("TX", "OFF");

	ask("TEST 10000000");
	run(10000000, 25000869, 100);
	set("FREQ", "7031000");
	run(10000000, 25000869, 1);
	expect(is_said("CAL_STATUS", "SPOILED") && oscillator_frequency() == was_at + 1000,
		"tuned by the operator, the radio is theirs, in their mode, and the test spoiled");

	ask("TEST 10000000");
	set("BAND", "20M");
	set("BAND", "40M");
	expect(is_said("FREQ", "7031000") && is_said("MODE", "CW"),
		"the band's memory is not of the carrier");
	ask("TEST 10000000");
	ask("STOP");
	now_ms += ELEVEN_MINUTES_MS;
	crystal_control_poll(now_ms);
	expect(oscillator_frequency() == was_at + 1000, "left alone, the radio is given back");
	expect(ask("TEST 10000000 wwv") < 0 && ask("TEST 10000000 ") < 0
			&& ask("TEST 10000000 WWV 5") < 0 && ask("TEST 10000000 LONGERWORD") < 0,
		"a source that is not one short word in capitals is refused");
	expect(ask("TEST 100") < 0 && ask("TEST") < 0 && ask("TEST 1e7") < 0,
		"what is no frequency is refused");
	expect(set("CAL_STATUS", "GOOD 1 0 0 0 26000000") < 0 && ask("SET") < 0,
		"and what was not measured cannot be set");
}

static void check_setting(void) {
	expect(is_said("CAL_CRYSTAL", "25000869 0") && ask("PREVIOUS") < 0,
		"at first there is none before this one");
	test_at_10_mhz(10000000, 25000850);
	expect(is_said("CAL_STATUS", "GOOD 10000000 0.760"), "a good test says by how much");
	expect(file_is(FILE_PATH, FILE_BEGINS "cal=25000869\n" FILE_ENDS), "and changes nothing");
	expect(ask("SET") == 0 && is_said("CAL_STATUS", "IN_USE 25000850")
			&& is_said("CAL_CRYSTAL", "25000850 25000869") && si5351_crystal() == 25000850,
		"SET puts it in use");
	expect(file_is(FILE_PATH, FILE_BEGINS "cal=25000850\n" FILE_ENDS),
		"and in the file, where nothing else is changed");
	expect(ask("SET") < 0, "once only");
	test_at_10_mhz(10000000, 25000850);
	expect(is_said("CAL_STATUS", "GOOD 10000000 0.000")
			|| is_said("CAL_STATUS", "GOOD 10000000 -0.000"),
		"tested again, the radio is right");
	hw_stand_in_card_clock(200);
	test_at_10_mhz(10000000, 25000850);
	expect(is_said("CAL_STATUS", "GOOD 10000000 0.0")
			|| is_said("CAL_STATUS", "GOOD 10000000 -0.0"),
		"and it is with a sound card that is 200 ppm fast");
	ask("TEST 10000000 TINYSA");
	run(10000000, 25000850, BLOCKS_AT_MOST);
	expect(is_said("CAL_STATUS", "GOOD 10000000 ") && ends_in("CAL_STATUS", " 200 TINYSA"),
		"and the result says where the carrier was from");
	hw_stand_in_card_clock(1500);
	test_at_10_mhz(10000000, 25000869);
	expect(is_said("CAL_STATUS", "CARD") && ask("SET") < 0,
		"a sound card that can not be timed sets nothing");
	expect(ends_in("CAL_STATUS", " OTHER"), "a source that was not told is OTHER");
	hw_stand_in_card_clock(0);
	expect(ask("PREVIOUS") == 0 && is_said("CAL_CRYSTAL", "25000869 25000850")
			&& si5351_crystal() == 25000869
			&& file_is(FILE_PATH, FILE_BEGINS "cal=25000869\n" FILE_ENDS),
		"PREVIOUS goes back");
	expect(ask("PREVIOUS") == 0 && is_said("CAL_CRYSTAL", "25000850 25000869"),
		"and once more undoes that");
	test_at_10_mhz(10000200, 25000850);
	expect(is_said("CAL_STATUS", "FAR") && ask("SET") < 0,
		"a carrier 20 parts per million off is not believed");
	ask("CLOSE");
}

int main(void) {
	printf("FREQ CAL's controls:\n");
	check_the_file();
	unlink(COPY_PATH);
	write_file(FILE_PATH, FILE_BEGINS "cal=25000869\n" FILE_ENDS);
	snprintf(hw_settings_file, HW_SETTINGS_PATH_MAX, "%s", FILE_PATH);
	if (setup() < 0 || radio_open() < 0 || crystal_control_open(FILE_PATH) < 0) {
		printf("the radio did not open\n");
		return EXIT_FAILURE;
	}
	check_lending();
	check_setting();
	teardown();
	si5351_set_crystal(25000000);
	expect(setup() == 0 && si5351_crystal() == 25000850, "a restart reads what was set");
	teardown();
	unlink(FILE_PATH);
	unlink(COPY_PATH);
	if (checks_failed) {
		printf("FREQ CAL's controls: %d checks FAILED\n", checks_failed);
		return EXIT_FAILURE;
	}
	printf("FREQ CAL's controls: all checks passed\n");
	return EXIT_SUCCESS;
}
