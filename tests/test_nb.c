// SPDX-License-Identifier: GPL-3.0-or-later
//
// test_nb.c — NB, the noise blanker, in the whole radio.
//
// It needs no radio: the hardware is tests/hw_stand_ins.c's, and the radio
// program, tools/sdr.c, is taken in whole, as tests/test_nr.c does. What the
// blanker makes of clicks is tests/test_noise_blanker.c's; this one is of where in
// the radio it is: before the receiver in every mode, and not in what is sent. The
// receiver is given hiss, with clicks in it or not, the same each time.

#define main main_of_the_radio_program
#include "../tools/sdr.c"
#undef main

#include <math.h>

#include "gpio.h"
#include "hw_stand_ins.h"

#define BLOCK AUDIO_BLOCK_FRAMES
#define BLOCKS_A_SECOND 93.75
#define HISS 4.0e6
#define CLICK 1.0e9
#define CLICK_EVERY 1500
#define MUTED_BLOCKS 60
#define HEARD_BLOCKS 200
#define LATE 256
// the wide filter of the decoders' modes is not quite the same for every place
// in a block: a shift of 256 samples alone puts 43 dB under it in FT8
#define SAME_DB -40.0
#define AGC_SETTLED_BLOCKS 1500
#define LET_GO_BLOCKS 8
#define OVER_BLOCKS 100
#define MIC_LEVEL 3.0e8
#define MIC_HZ 1000.0

static int checks_failed;
static double test_ms = 1000;
static int has_clicks;
static long clicks_at;
static int32_t speaker_block[BLOCK];
static int32_t sent_block[BLOCK];
static int32_t heard[2][HEARD_BLOCKS * BLOCK];
static int32_t sent[2][OVER_BLOCKS * BLOCK];
static char test_folder[] = "/tmp/zbitxre_nb_XXXXXX";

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

	for (i = 0; i < BLOCK; i++, clicks_at++) {
		receiver[i] = (int32_t)(HISS * (2.0 * rand() / RAND_MAX - 1));
		if (has_clicks && clicks_at % CLICK_EVERY == 0)
			receiver[i] = CLICK;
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

// the AGC is off, except for with_the_agc()
static void listen(const char *mode, const char *nb, int with_clicks, int32_t *into) {
	int b;

	set("MODE", "2TONE");
	set("NB", "OFF");
	set("NB", nb);
	run(2);
	set("MODE", mode);
	srand(1);
	clicks_at = 0;
	has_clicks = with_clicks;
	run(MUTED_BLOCKS);
	for (b = 0; b < HEARD_BLOCKS; b++) {
		one_block();
		memcpy(into + b * BLOCK, speaker_block, sizeof(speaker_block));
	}
	has_clicks = 0;
}

// how far two that should be the same are apart, against the first, in dB, when
// the second is so many samples late
static double apart_db(const int32_t *a, const int32_t *b, int late) {
	static int32_t wrong[HEARD_BLOCKS * BLOCK];
	int count = HEARD_BLOCKS * BLOCK - late;
	int i;

	for (i = 0; i < count; i++)
		wrong[i] = b[i + late] - a[i];
	return 10 * log10(power(wrong, count) / power(a, count));
}

static void in_mode(const char *mode) {
	double with_off;
	double with_on;
	char what[80];

	listen(mode, "OFF", 0, heard[0]);
	listen(mode, "ON", 0, heard[1]);
	snprintf(what, sizeof(what), "in %s hiss is as it was, only 2.7 ms late", mode);
	expect(power(heard[0], BLOCK) > 1 && apart_db(heard[0], heard[1], LATE) < SAME_DB, what);
	listen(mode, "OFF", 1, heard[1]);
	with_off = apart_db(heard[0], heard[1], 0);
	listen(mode, "ON", 1, heard[1]);
	with_on = apart_db(heard[0], heard[1], LATE);
	snprintf(what, sizeof(what), "clicks %+.0f dB against it are brought to %+.0f", with_off, with_on);
	expect(with_off > 0 && with_on < -10, what);
	listen(mode, "OFF", 0, heard[1]);
	expect(!memcmp(heard[0], heard[1], sizeof(heard[0])), "and OFF again every sample is as it was");
}

static double loudness_with_agc(const char *nb, int with_clicks) {
	set("NB", nb);
	has_clicks = with_clicks;
	run(AGC_SETTLED_BLOCKS);
	listen("USB", nb, with_clicks, heard[1]);
	return 10 * log10(power(heard[1], HEARD_BLOCKS * BLOCK));
}

// how loud the hiss is between the clicks would need them taken out of the sum.
// It is enough that with them blanked it is as loud as with none
static void with_the_agc(void) {
	double alone;
	double blanked;

	set("MODE", "USB");
	set("AGC", "FAST");
	alone = loudness_with_agc("OFF", 0);
	blanked = loudness_with_agc("ON", 1);
	printf("          with the AGC, hiss with its clicks blanked is %+.1f dB against hiss alone\n",
		blanked - alone);
	expect(fabs(blanked - alone) < 1.5, "the AGC does not turn down for clicks");
	set("AGC", "OFF");
}

static void ptt(int is_down) {
	gpio_write(board_in_use()->ptt_pin, !is_down);
}

static void an_over(void) {
	int nb;
	int b;

	for (nb = 0; nb < 2; nb++) {
		set("NB", "OFF");
		if (nb)
			set("NB", "ON");
		set("MODE", "USB");
		run(MUTED_BLOCKS);
		ptt(1);
		for (b = 0; b < OVER_BLOCKS; b++) {
			one_block();
			memcpy(sent[nb] + b * BLOCK, sent_block, sizeof(sent_block));
		}
		ptt(0);
		do
			one_block();
		while (is("TX", "ON"));
		run(LET_GO_BLOCKS + 4);
	}
	expect(power(sent[0], OVER_BLOCKS * BLOCK) > 1e6 && !memcmp(sent[0], sent[1], sizeof(sent[0])),
		"what is transmitted is the same with NB as without");
	expect(power(speaker_block, BLOCK) > 1e3, "and after it the receiver is heard again");
}

static void the_control(void) {
	expect(is("NB", "OFF"), "NB is OFF until it is set");
	expect(set("NB", "5") < 0 && is("NB", "OFF"), "it is OFF or ON");
	expect(set("NB", "ON") >= 0 && is("NB", "ON"), "and is set");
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

	printf("the noise blanker in the radio:\n");
	the_control();
	in_mode("USB");
	in_mode("LSB");
	in_mode("CW");
	in_mode("AM");
	in_mode("FT8");
	in_mode("JTTY");
	with_the_agc();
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
