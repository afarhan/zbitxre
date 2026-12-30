// SPDX-License-Identifier: GPL-3.0-or-later
//
// test_nr.c — DNR, the noise reduction, in the whole radio.
//
// It needs no radio: the hardware is tests/hw_stand_ins.c's, and the radio
// program, tools/sdr.c, is taken in whole, as tests/test_comp.c does. What the
// noise reduction makes of a voice is tests/test_noise_reduction.c's; this one
// is of where in the radio it is: in the modes that are listened to and in no
// other, and at 0 nowhere. The receiver is given hiss, the same each time.

#define main main_of_the_radio_program
#include "../tools/sdr.c"
#undef main

#include <math.h>

#include "gpio.h"
#include "hw_stand_ins.h"

#define BLOCK AUDIO_BLOCK_FRAMES
#define BLOCKS_A_SECOND 93.75
#define HISS 4.0e6
#define MUTED_BLOCKS 60
#define HEARD_BLOCKS 200
#define SETTLED_BLOCKS 60
#define LET_GO_BLOCKS 8
#define OVER_BLOCKS 100
#define MIC_LEVEL 3.0e8
#define MIC_HZ 1000.0

static int checks_failed;
static double test_ms = 1000;
static int32_t speaker_block[BLOCK];
static int32_t sent_block[BLOCK];
static int32_t heard[2][HEARD_BLOCKS * BLOCK];
static int32_t sent[2][OVER_BLOCKS * BLOCK];
static char test_folder[] = "/tmp/zbitxre_nr_XXXXXX";

/* what hw_stand_ins.c has not, since no test asked */

int i2c_receive_counted(uint8_t address, uint8_t *bytes, int room) {
	(void)address;
	(void)bytes;
	(void)room;
	return -1;
}

int i2c_send(uint8_t address, const uint8_t *bytes, int count) {
	(void)address;
	(void)bytes;
	(void)count;
	return -1;
}

void audio_get_report(struct audio_report *report) { memset(report, 0, sizeof(*report)); }
int audio_get_levels(struct audio_levels *levels) { (void)levels; return -1; }
int audio_reopen(void) { return -1; }
void audio_take_snapshot(void) { }
const int32_t *audio_get_snapshot(void) { return NULL; }
void audio_record(int on) { (void)on; }
const int32_t *audio_record_next(void) { return NULL; }
void audio_record_taken(void) { }
long audio_record_dropped(void) { return 0; }
void audio_play(int on) { (void)on; }
int audio_play_has_room(void) { return 0; }
void audio_play_put(const int32_t *block) { (void)block; }
int audio_play_is_dry(void) { return 1; }
long audio_play_underruns(void) { return 0; }

static void expect(int ok, const char *what) {
	if (ok) {
		printf("  ok      %s\n", what);
		return;
	}
	printf("  FAILED  %s\n", what);
	checks_failed++;
}

static void one_block(void) {
	static int32_t receiver[BLOCK];
	static int32_t microphone[BLOCK];
	struct audio_block block = { receiver, microphone, speaker_block, sent_block, BLOCK };
	int i;

	for (i = 0; i < BLOCK; i++) {
		receiver[i] = (int32_t)(HISS * (2.0 * rand() / RAND_MAX - 1));
		microphone[i] = (int32_t)(MIC_LEVEL * sin(2 * M_PI * MIC_HZ * i / AUDIO_RATE_HZ));
	}
	hw_stand_in_block(&block);
	test_ms += 1000 / BLOCKS_A_SECOND;
	follow_ptt((long)test_ms);
}

static void run(int blocks) {
	while (blocks-- > 0) {
		one_block();
		usleep(200);
	}
}

static int set(const char *name, const char *value) {
	char why[CONTROL_WHY_MAX];

	return control_set(name, value, ORIGIN_NONE, why, sizeof(why));
}

static int is(const char *name, const char *value) {
	return !strcmp(control_get(name), value);
}

static double power(const int32_t *at, int count) {
	double sum = 0;
	int i;

	for (i = 0; i < count; i++)
		sum += (double)at[i] * at[i];
	return sum / count + 1;
}

// AM's hiss is a rectified one, which stands well off nought and is not heard
// for that: it is what moves that is
static double power_heard(const int32_t *at, int count) {
	double mean = 0;
	int i;

	for (i = 0; i < count; i++)
		mean += (double)at[i] / count;
	return power(at, count) - mean * mean + 1;
}

// the AGC is off, so that what is heard does not depend on what came before
static void listen(const char *mode, const char *nr, int32_t *into) {
	int b;

	set("MODE", "2TONE");
	set("DNR", nr);
	run(2);
	set("MODE", mode);
	srand(1);
	run(MUTED_BLOCKS);
	for (b = 0; b < HEARD_BLOCKS; b++) {
		one_block();
		memcpy(into + b * BLOCK, speaker_block, sizeof(speaker_block));
	}
}

static void is_reduced_in(const char *mode) {
	int from = SETTLED_BLOCKS * BLOCK;
	int count = (HEARD_BLOCKS - SETTLED_BLOCKS) * BLOCK;
	double down_db;
	char what[80];

	listen(mode, "0", heard[0]);
	listen(mode, "6", heard[1]);
	down_db = 10 * log10(power_heard(heard[0] + from, count) / power_heard(heard[1] + from, count));
	snprintf(what, sizeof(what), "in %s the hiss is %.1f dB down at 6", mode, down_db);
	expect(down_db > 9 && down_db < 12.5, what);
	listen(mode, "0", heard[1]);
	expect(!memcmp(heard[0], heard[1], sizeof(heard[0])), "and back at 0 every sample is as it was");
}

static void is_left_alone_in(const char *mode) {
	char what[80];

	listen(mode, "0", heard[0]);
	listen(mode, "10", heard[1]);
	snprintf(what, sizeof(what), "in %s nothing changes, at 10", mode);
	expect(!memcmp(heard[0], heard[1], sizeof(heard[0])) && power(heard[0], BLOCK) > 1, what);
}

// DIGI is no mode of the control's, but the core has it, received by USB's
// modem
static void in_digi(void) {
	char answer[100];
	char request[] = "r1:mode=DIGI";
	int b;
	int nr;

	for (nr = 0; nr < 2; nr++) {
		set("DNR", "0");
		if (nr)
			set("DNR", "10");
		sdr_request(request, answer);
		srand(1);
		run(4);
		for (b = 0; b < HEARD_BLOCKS; b++) {
			one_block();
			memcpy(heard[nr] + b * BLOCK, speaker_block, sizeof(speaker_block));
		}
	}
	expect(!memcmp(heard[0], heard[1], sizeof(heard[0])), "in DIGI nothing changes, at 10");
}

static void ptt(int is_down) {
	gpio_write(board_in_use()->ptt_pin, !is_down);
}

static void an_over(void) {
	double before;
	double after;
	int nr;
	int b;

	for (nr = 0; nr < 2; nr++) {
		set("MODE", "2TONE");
		set("DNR", "0");
		if (nr)
			set("DNR", "6");
		run(2);
		set("MODE", "USB");
		run(MUTED_BLOCKS + SETTLED_BLOCKS);
		before = 0;
		for (b = 0; b < 20; b++) {
			one_block();
			before += power(speaker_block, BLOCK) / 20;
		}
		ptt(1);
		for (b = 0; b < OVER_BLOCKS; b++) {
			one_block();
			memcpy(sent[nr] + b * BLOCK, sent_block, sizeof(sent_block));
		}
		ptt(0);
		do
			one_block();
		while (is("TX", "ON"));
		run(LET_GO_BLOCKS + 4);
		after = 0;
		for (b = 0; b < 20; b++) {
			one_block();
			after += power(speaker_block, BLOCK) / 20;
		}
	}
	expect(power(sent[0], OVER_BLOCKS * BLOCK) > 1e6 && !memcmp(sent[0], sent[1], sizeof(sent[0])),
		"what is transmitted is the same with DNR as without");
	printf("          the hiss just after an over is %+.1f dB against before it\n", 10 * log10(after / before));
	expect(fabs(10 * log10(after / before)) < 1.5, "and after an over the noise is still known");
}

static void the_control(void) {
	expect(is("DNR", "0"), "DNR is 0 until it is set");
	expect(set("DNR", "11") < 0 && set("DNR", "-1") < 0 && is("DNR", "0"), "it is from 0 to 10");
	expect(set("DNR", "6") >= 0 && is("DNR", "6"), "and is set");
}

// the logbook has a control NR, the exchange sent. When the noise reduction was
// NR too, the logbook's was refused, and with it LOGGER, so that SAVE did nothing
static void beside_the_logbook(void) {
	expect(logger_open() == 0 && control_get("LOGGER") != NULL,
		"the logbook has all its controls beside the radio's");
	expect(set("NR", "001") >= 0 && is("NR", "001") && is("DNR", "6"),
		"and the exchange sent is not the noise reduction");
	set("LOGGER", "WIPE");
	expect(is("NR", "") && is("DNR", "6"), "nor is it wiped with the entry");
}

int main(void) {
	char command[128];

	if (mkdtemp(test_folder) == NULL)
		return 1;
	hw_stand_in_radio("sbitxv3");
	if (setup() < 0)
		return 1;
	radio_open();
	control_register(&voip_tx);
	control_on_change(on_control_changed);
	set("AGC", "OFF");

	printf("noise reduction in the radio:\n");
	the_control();
	beside_the_logbook();
	is_reduced_in("USB");
	is_reduced_in("LSB");
	is_reduced_in("CW");
	is_reduced_in("CWR");
	is_reduced_in("AM");
	is_left_alone_in("FT8");
	is_left_alone_in("JTTY");
	is_left_alone_in("2TONE");
	in_digi();
	an_over();
	teardown();

	snprintf(command, sizeof(command), "rm -r %s", test_folder);
	if (system(command) != 0)
		printf("%s was not removed\n", test_folder);
	if (checks_failed) {
		printf("%d checks failed\n", checks_failed);
		return 1;
	}
	printf("all checks passed\n");
	return 0;
}
