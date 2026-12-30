// SPDX-License-Identifier: GPL-3.0-or-later
//
// test_comp.c — COMP, the speech compressor, in the whole radio.
//
// It needs no radio: the hardware is tests/hw_stand_ins.c's, and the radio
// program, tools/sdr.c, is taken in whole. What
// the compressor makes of speech is tests/test_speech_compressor.c's; this one
// is of what the sound card is given for the transmitter, from the PTT going
// down to its being let go, in the modes that have COMP and one that has not.
//
// The limit is not taken from the compressor: 2TONE is transmitted, and its
// peaks are what speech is held to.

#define main main_of_the_radio_program
#include "../tools/sdr.c"
#undef main

#include <math.h>

#include "gpio.h"
#include "hw_stand_ins.h"
#include "wav_file.h"

#define BLOCK AUDIO_BLOCK_FRAMES
#define BLOCKS_A_SECOND 93.75
#define SPEECH_FILE "tests/rade_speech.wav"
#define SPEECH_UP 6
#define SPEECH_MOST (16000 * 12)
#define OVER_BLOCKS 560
#define MUTED_BLOCKS 26
#define LET_GO_BLOCKS 8
#define QUIET 5.0e6
#define TONE_HZ 1000.0
#define PEAK_SLACK_DB 0.5

static int checks_failed;
static double test_ms = 1000;
static int32_t speech[SPEECH_MOST];
static int speech_count;
static long mic_at;
static double mic_level;
static int is_mic_a_tone;
static int32_t sent_block[BLOCK];
static int32_t over[4][OVER_BLOCKS * BLOCK];
static char test_folder[] = "/tmp/zbitxre_comp_XXXXXX";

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
	static int32_t speaker[BLOCK];
	struct audio_block block = { receiver, microphone, speaker, sent_block, BLOCK };
	int i;

	for (i = 0; i < BLOCK; i++, mic_at++) {
		if (is_mic_a_tone)
			microphone[i] = (int32_t)(mic_level * sin(2 * M_PI * TONE_HZ * (mic_at % AUDIO_RATE_HZ) / AUDIO_RATE_HZ));
		else
			microphone[i] = (int32_t)(mic_level * speech[mic_at / SPEECH_UP % speech_count] / 32768);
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

static void ptt(int is_down) {
	gpio_write(board_in_use()->ptt_pin, !is_down);
}

static int is_silent(const int32_t *at, int count) {
	int i;

	for (i = 0; i < count; i++) {
		if (at[i] != 0)
			return 0;
	}
	return 1;
}

// the PTT is held for an over with the microphone from its beginning
static void send_over(const char *mode, const char *comp, int32_t *into) {
	int b;

	set("MODE", mode);
	set("COMP", comp);
	run(30);
	ptt(1);
	one_block();
	mic_at = 0;
	for (b = 0; b < OVER_BLOCKS; b++) {
		one_block();
		memcpy(into + b * BLOCK, sent_block, sizeof(sent_block));
	}
	ptt(0);
	run(LET_GO_BLOCKS);
	expect(is("TX", "OFF") && is_silent(sent_block, BLOCK), "the PTT let go, nothing more is sent");
}

// the sbitx sends at a quarter of the sound card's rate, where two samples
// one after the other are a quarter of a turn apart
static double envelope_peak(const int32_t *at, int count) {
	double most = 0;
	int i;

	for (i = 0; i < count - 1; i++)
		most = fmax(most, hypot(at[i], at[i + 1]));
	return most;
}

static double power(const int32_t *at, int count) {
	double sum = 0;
	int i;

	for (i = 0; i < count; i++)
		sum += (double)at[i] * at[i];
	return sum / count;
}

static double limit_of_2tone(void) {
	double peak;

	set("MODE", "2TONE");
	run(10);
	set("TX", "ON");
	run(100);
	peak = envelope_peak(sent_block, BLOCK);
	run(1);
	peak = fmax(peak, envelope_peak(sent_block, BLOCK));
	set("TX", "OFF");
	run(4);
	return peak;
}

static void speech_in(const char *mode, double limit) {
	int count = (OVER_BLOCKS - MUTED_BLOCKS) * BLOCK;
	const int32_t *plain = over[0] + MUTED_BLOCKS * BLOCK;
	const int32_t *pressed = over[1] + MUTED_BLOCKS * BLOCK;
	double plain_db;
	double pressed_db;

	printf("%s\n", mode);
	mic_level = 6.0e8;
	send_over(mode, "0", over[0]);
	send_over(mode, "10", over[1]);
	plain_db = 20 * log10(envelope_peak(plain, count) / limit);
	pressed_db = 20 * log10(envelope_peak(pressed, count) / limit);
	printf("          peaks against 2TONE's: %+.1f dB with COMP 0, %+.1f with COMP 10\n", plain_db, pressed_db);
	expect(plain_db > 3, "with COMP 0 loud speech goes over 2TONE's peaks, as it did");
	expect(pressed_db < PEAK_SLACK_DB && pressed_db > -2, "with COMP 10 it is held to them");
	expect(power(pressed, count) / pow(10, pressed_db / 10) > 2 * power(plain, count) / pow(10, plain_db / 10),
		"and is more than twice as strong for its peaks");
	send_over(mode, "0", over[2]);
	expect(!memcmp(over[0], over[2], sizeof(over[0])), "back at 0, every sample sent is as it was");
	send_over(mode, "10", over[2]);
	expect(!memcmp(over[1], over[2], sizeof(over[1])), "an over does not depend on the one before");
}

static void quiet_tone(void) {
	int late = OVER_BLOCKS / 2 * BLOCK;
	double raised_db;

	printf("a quiet tone\n");
	is_mic_a_tone = 1;
	mic_level = QUIET;
	send_over("USB", "0", over[0]);
	send_over("USB", "10", over[1]);
	raised_db = 10 * log10(power(over[1] + late, late) / power(over[0] + late, late));
	printf("          raised by %.2f dB\n", raised_db);
	expect(fabs(raised_db - 10.5) < 0.3, "is raised by 10.5 dB with COMP 10");
	is_mic_a_tone = 0;
}

// the operator stops speaking as the PTT is let go. The radio sends until it is
// sure of the PTT, and by then the last of the speech is to have come through
static void the_last_word(void) {
	double loud;
	double last = 0;
	int blocks = 0;

	printf("the last word\n");
	is_mic_a_tone = 1;
	mic_level = 1.4e8;
	set("MODE", "USB");
	set("COMP", "10");
	run(30);
	ptt(1);
	run(100);
	loud = power(sent_block, BLOCK);
	mic_level = 0;
	ptt(0);
	do {
		one_block();
		if (!is_silent(sent_block, BLOCK))
			last = power(sent_block, BLOCK);
	} while (is("TX", "ON") && ++blocks < 100);
	printf("          %d blocks after the PTT was let go, the last %.0f dB under the speech\n",
		blocks + 1, 10 * log10(loud / (last + 1)));
	expect(is("TX", "OFF") && last < loud / 1000, "is sent to its end with COMP 10");
	run(LET_GO_BLOCKS);
	is_mic_a_tone = 0;
}

static void in_am(void) {
	printf("AM\n");
	mic_level = 1.0e8;
	send_over("AM", "0", over[0]);
	send_over("AM", "10", over[1]);
	expect(!is_silent(over[0], OVER_BLOCKS * BLOCK) && !memcmp(over[0], over[1], sizeof(over[0])),
		"is sent the same with COMP 10 as with 0");
}

static void the_control(void) {
	printf("the control\n");
	expect(is("COMP", "0"), "COMP is 0 until it is set");
	expect(set("COMP", "11") < 0 && set("COMP", "-1") < 0 && is("COMP", "0"), "it is from 0 to 10");
	expect(set("COMP", "4") >= 0 && is("COMP", "4"), "and is set");
}

int main(void) {
	char command[128];
	struct wav_file wav;
	double limit;

	if (mkdtemp(test_folder) == NULL || wav_open(&wav, SPEECH_FILE) < 0)
		return 1;
	speech_count = wav_read(&wav, speech, SPEECH_MOST);
	wav_close(&wav);
	hw_stand_in_radio("sbitxv3");
	if (setup() < 0)
		return 1;
	radio_open();
	control_register(&voip_tx);
	control_on_change(on_control_changed);

	the_control();
	limit = limit_of_2tone();
	expect(limit > 0, "2TONE is sent");
	speech_in("USB", limit);
	speech_in("LSB", limit);
	quiet_tone();
	the_last_word();
	in_am();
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
