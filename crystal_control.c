// SPDX-License-Identifier: GPL-3.0-or-later
//
// crystal_control.c — the controls that check the radio's crystal against a
// carrier and set it, for FREQ CAL in SET.
//
// Asked for by KK4DAS on 28 December 2026. crystal_check.c measures, and
// crystal_file.c keeps the figure; this tunes the radio to the carrier and
// back, and decides what may be set. clients/gtk/calibration_page.c is the
// page.
//
// THE CONTROLS, in a group of their own, CRYSTAL:
//
//   CAL_DO       what is to be done:
//                  TEST 10000000 WWV
//                                  listen to the carrier at so many hertz,
//                                  which is from WWV
//                  STOP            stop listening
//                  SET             use the crystal just measured
//                  PREVIOUS        go back to the one before
//                  CLOSE           done: back to the operator's frequency
//   CAL_CRYSTAL  the crystal in use and the one before it, in hertz, 0 if
//                there was none: "25000869 25000850".
//   CAL_STATUS   how it goes, a word and what belongs to it:
//                  IDLE
//                  LISTENING <carrier hz> <seconds so far>
//                  GOOD <carrier hz> <off by, ppm> <dB> <spread hz> <crystal>
//                       <how fast the sound card's clock is, ppm> <source>
//                and, in the same form as GOOD but not to be set, WEAK,
//                UNCLEAR, UNSTEADY, STRONG, FAR and, when the sound card's
//                clock could not be timed, CARD; and
//                  SPOILED         the radio was tuned meanwhile
//                  IN_USE <crystal>
//                "Off by" is plus when the radio reads high.
//
// The source is a word for where the carrier comes from, and the radio only
// repeats it: the page says WWV, CHU, TINYSA or OTHER, and one that is not
// told is OTHER. KK4DAS asked for it on the evening of 28 December 2026, after
// testing with WWV and a tinySA by turns on the same frequencies: what the
// radio prints is kept in /tmp/sdr.out, and there was no telling which was
// which.
//
// THE RADIO IS LENT
//
// While it listens the radio is on the carrier's frequency, in AM so that WWV
// is heard as it is meant to be. radio.c's radio_lend() does it without
// touching FREQ, MODE or BAND, so the bands' memories are not disturbed, and
// if the program stops there the radio opens again where the operator was. It
// stays there after a test, for another, until CLOSE. The radio does not
// transmit while it is lent: a signal generator may be on the antenna socket.
//
// The operator comes first: whoever tunes the radio or changes its mode has
// it back at once, and the test is SPOILED. And a page that went away without
// saying CLOSE does not keep it: ten minutes after the last thing asked for,
// it is given back.
//
// WHAT MAY BE SET
//
// Only what was measured GOOD, and once. If the file has a crystal already,
// one more than 10 parts per million from it is FAR and is refused: a TCXO
// does not move so far, and the reference is likelier to be wrong. A radio
// with none in its file is taken to have 25 MHz, and may be 50 off.
//
// PREVIOUS is read from the copy that crystal_file.c makes of the file before
// it changes it, which is why it is still there after a restart. Going back
// makes a copy too, so PREVIOUS once more undoes it.
//
// Setting waits for the drive, which has been seen to take half a second.
// It is one press, in receive, and the sound does not stop for it.

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "control.h"
#include "crystal_check.h"
#include "crystal_control.h"
#include "crystal_file.h"
#include "radio.h"
#include "sdr.h"
#include "si5351.h"

#define PATH_ROOM 300
#define COPY_ENDS ".before_cal"
#define CRYSTAL_UNSAID_HZ 25000000u
#define FAR_PPM 10.0
#define LENT_AT_MOST_MS (10 * 60 * 1000L)
#define BEGIN_WITHIN_MS 1000
#define LISTENING_MODE "AM"
#define SOURCE_ROOM 9
#define SOURCE_UNSAID "OTHER"

static char settings_path[PATH_ROOM];
static char copy_path[PATH_ROOM];
static long poll_ms;
static long asked_ms;
static int is_begin_due;
static uint32_t reference_hz;
static char source[SOURCE_ROOM];
static uint32_t measured_hz;
static int seconds_said;

static void say(const char *status) {
	control_update("CAL_STATUS", status);
}

static uint32_t crystal_before(void) {
	uint32_t hz;
	FILE *copy = fopen(copy_path, "r");

	if (copy == NULL)
		return CRYSTAL_FILE_NONE;
	fclose(copy);
	hz = crystal_file_read(copy_path);
	if (hz == CRYSTAL_FILE_NONE)
		return CRYSTAL_UNSAID_HZ;
	return hz;
}

static void say_the_crystals(void) {
	char text[CONTROL_VALUE_MAX];

	snprintf(text, sizeof(text), "%u %u", (unsigned)si5351_crystal(),
		(unsigned)crystal_before());
	control_update("CAL_CRYSTAL", text);
}

static void stop_listening(void) {
	is_begin_due = 0;
	crystal_check_stop();
}

static int is_listening(void) {
	return is_begin_due || crystal_check_state() != CRYSTAL_CHECK_IDLE;
}

static void say_seconds(int seconds) {
	char text[CONTROL_VALUE_MAX];

	if (seconds == seconds_said)
		return;
	seconds_said = seconds;
	snprintf(text, sizeof(text), "LISTENING %u %d", (unsigned)reference_hz, seconds);
	say(text);
}

static int is_a_source(const char *word) {
	size_t length = strlen(word);

	return length > 0 && length < SOURCE_ROOM
		&& strspn(word, "ABCDEFGHIJKLMNOPQRSTUVWXYZ") == length;
}

static int begin_test(const char *hz_and_source, char *why, int room) {
	const char *from = SOURCE_UNSAID;
	char *end;
	long hz = strtol(hz_and_source, &end, 10);

	if (*end == ' ') {
		from = end + 1;
		if (!is_a_source(from)) {
			snprintf(why, room, "the source is a word of up to 8 capitals");
			return -1;
		}
	} else if (*end != 0)
		hz = 0;
	if (hz < (long)CRYSTAL_CHECK_REFERENCE_MIN_HZ
			|| hz > (long)CRYSTAL_CHECK_REFERENCE_MAX_HZ) {
		snprintf(why, room, "a frequency from 1 to 30 MHz");
		return -1;
	}
	stop_listening();
	measured_hz = 0;
	if (radio_lend((int)hz, LISTENING_MODE) < 0) {
		snprintf(why, room, "not while the radio is transmitting");
		return -1;
	}
	reference_hz = (uint32_t)hz;
	snprintf(source, sizeof(source), "%s", from);
	is_begin_due = 1;
	seconds_said = -1;
	say_seconds(0);
	return 0;
}

static int use_crystal(uint32_t hz, char *why, int room) {
	char text[CONTROL_VALUE_MAX];

	if (hz < SI5351_CRYSTAL_MIN_HZ || hz > SI5351_CRYSTAL_MAX_HZ) {
		snprintf(why, room, "that is not a crystal the radio can have");
		return -1;
	}
	if (crystal_file_write(settings_path, copy_path, hz) < 0) {
		snprintf(why, room, "the settings file could not be written: nothing is changed");
		return -1;
	}
	stop_listening();
	measured_hz = 0;
	sdr_use_crystal(hz);
	say_the_crystals();
	snprintf(text, sizeof(text), "IN_USE %u", (unsigned)hz);
	say(text);
	return 0;
}

static int apply_do(struct control *c, const char *value, char *why, int room) {
	(void)c;
	asked_ms = poll_ms;
	if (!strncmp(value, "TEST ", strlen("TEST ")))
		return begin_test(value + strlen("TEST "), why, room);
	if (!strcmp(value, "STOP")) {
		stop_listening();
		say("IDLE");
		return 0;
	}
	if (!strcmp(value, "CLOSE")) {
		crystal_control_close();
		return 0;
	}
	if (!strcmp(control_get("TX"), "ON")) {
		snprintf(why, room, "not while the radio is transmitting");
		return -1;
	}
	if (!strcmp(value, "SET")) {
		if (measured_hz == 0) {
			snprintf(why, room, "there is no good test to set it from");
			return -1;
		}
		return use_crystal(measured_hz, why, room);
	}
	if (!strcmp(value, "PREVIOUS")) {
		if (crystal_before() == CRYSTAL_FILE_NONE) {
			snprintf(why, room, "there is none before this one");
			return -1;
		}
		return use_crystal(crystal_before(), why, room);
	}
	snprintf(why, room, "TEST and a frequency, STOP, SET, PREVIOUS or CLOSE");
	return -1;
}

static int apply_said(struct control *c, const char *value, char *why, int room) {
	(void)c;
	(void)value;
	snprintf(why, room, "the radio says this, and it is not set");
	return -1;
}

static struct control do_control = {
	.group = "CRYSTAL", .name = "CAL_DO", .kind = CONTROL_ACTION,
	.choices = "", .apply = apply_do,
};

static struct control crystal_said = {
	.group = "CRYSTAL", .name = "CAL_CRYSTAL", .kind = CONTROL_TEXT,
	.apply = apply_said,
};

static struct control status_said = {
	.group = "CRYSTAL", .name = "CAL_STATUS", .kind = CONTROL_TEXT,
	.value = "IDLE", .apply = apply_said,
};

static const char *word_for(const struct crystal_check_result *result) {
	if (result->carrier.finding == CARRIER_WEAK)
		return "WEAK";
	if (result->carrier.finding == CARRIER_UNCLEAR)
		return "UNCLEAR";
	if (result->carrier.finding == CARRIER_UNSTEADY)
		return "UNSTEADY";
	if (result->carrier.finding == CARRIER_TOO_STRONG)
		return "STRONG";
	if (!result->is_card_timed)
		return "CARD";
	if (crystal_file_read(settings_path) != CRYSTAL_FILE_NONE
			&& fabs(result->error_ppm) > FAR_PPM)
		return "FAR";
	return "GOOD";
}

static void finish_test(void) {
	struct crystal_check_result result;
	char text[CONTROL_VALUE_MAX];
	const char *word;

	if (crystal_check_finish(&result) < 0) {
		say("SPOILED");
		return;
	}
	word = word_for(&result);
	if (!strcmp(word, "GOOD"))
		measured_hz = result.crystal_hz;
	snprintf(text, sizeof(text), "%s %u %.3f %.0f %.2f %u %.0f %s", word, (unsigned)reference_hz,
		result.error_ppm, result.carrier.strength_db, result.carrier.spread_hz,
		(unsigned)result.crystal_hz, result.card_ppm, source);
	say(text);
}

static void follow_test(void) {
	if (is_begin_due) {
		if (crystal_check_begin(reference_hz) == 0)
			is_begin_due = 0;
		else if (poll_ms - asked_ms > BEGIN_WITHIN_MS) {
			stop_listening();
			say("SPOILED");
		}
		return;
	}
	if (crystal_check_state() == CRYSTAL_CHECK_LISTENING)
		say_seconds(crystal_check_seconds());
	if (crystal_check_state() == CRYSTAL_CHECK_HEARD)
		finish_test();
	if (crystal_check_state() == CRYSTAL_CHECK_SPOILED) {
		stop_listening();
		say("SPOILED");
	}
}

void crystal_control_poll(long now_ms) {
	poll_ms = now_ms;
	if (radio_is_lent()) {
		follow_test();
		if (now_ms - asked_ms > LENT_AT_MOST_MS)
			crystal_control_close();
		return;
	}
	// the operator has taken the radio back
	if (is_listening()) {
		stop_listening();
		say("SPOILED");
	}
}

void crystal_control_close(void) {
	stop_listening();
	measured_hz = 0;
	radio_take_back();
	say("IDLE");
}

int crystal_control_open(const char *settings_file) {
	if (snprintf(settings_path, sizeof(settings_path), "%s", settings_file)
				>= (int)sizeof(settings_path)
			|| snprintf(copy_path, sizeof(copy_path), "%s%s", settings_file, COPY_ENDS)
				>= (int)sizeof(copy_path))
		return -1;
	if (control_register(&do_control) < 0 || control_register(&crystal_said) < 0
			|| control_register(&status_said) < 0)
		return -1;
	say_the_crystals();
	return 0;
}
