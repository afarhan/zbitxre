// SPDX-License-Identifier: GPL-3.0-or-later
//
// test_recorder.c — a contact recorded, and a voice clip recorded, heard and
// transmitted, by the whole radio.
//
// It needs no radio: the hardware is tests/hw_stand_ins.c's. The radio
// program itself, tools/sdr.c, is taken in whole, with its main() under
// another name, since how the PTT, TX and a clip go together is in its
// follow_ptt(), and that is what must never leave the transmitter on. The
// test takes the main loop's place: it hands the radio a block, and lets the
// clock go on by a block, then has the recorder and the PTT looked at.
//
// The receiver is given a tone that is heard at HEARD_HZ, and the microphone
// one of MIC_HZ on top of a standing level, so that it is seen in a recording
// which of them is where.
//
//     build/test_recorder            as an sbitx v3
//     build/test_recorder zbitx      as a zbitx
//
// The two differ in where the receiver's middle is, in the order the
// transmitter is switched, and in the filters.

#define main main_of_the_radio_program
#include "../tools/sdr.c"
#undef main

#include <dirent.h>
#include <math.h>
#include <stdatomic.h>
#include <sys/statvfs.h>

#include "gpio.h"
#include "hw_stand_ins.h"
#include "wav_file.h"

#define BLOCK AUDIO_BLOCK_FRAMES
#define BLOCKS_A_SECOND 93.75
#define BIN_HZ 46.875
#define HEARD_HZ 1000.0
#define MIC_HZ 700.0
#define OTHER_MIC_HZ 1500.0
#define MIC_LEVEL 1.4e8
#define STANDING_LEVEL 2.0e8
#define RATE 16000.0
#define FILE_MOST (16000 * 60)
#define FOLDER_ROOM 64
#define NAME_ROOM 512
#define SAVING_TAKES_MS 3000
#define DRIVE_WAITED_MS 10000

static int checks_failed;
static double test_ms = 1000;
static double if_phase;
static double mic_phase;
static double mic_hz = MIC_HZ;
static double if_hz;
static double sent_power;
static double sent_peak;
static double speaker_power;
static int32_t sent_block[BLOCK];
static char test_folder[] = "/tmp/zbitxre_recorder_XXXXXX";
static char contacts[FOLDER_ROOM];
static char clip_file[FOLDER_ROOM];
static int32_t samples[FILE_MOST];
static char last_said[128];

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

// the drive, which can be made to stall and to be full
static atomic_int is_drive_stalled;
static atomic_int is_writer_held;
static atomic_int is_drive_full_now;

int fdatasync(int file) {
	(void)file;
	while (atomic_load(&is_drive_stalled)) {
		atomic_store(&is_writer_held, 1);
		usleep(1000);
	}
	atomic_store(&is_writer_held, 0);
	return 0;
}

int statvfs(const char *path, struct statvfs *drive) {
	(void)path;
	memset(drive, 0, sizeof(*drive));
	drive->f_frsize = 4096;
	drive->f_bavail = 90000000;
	if (atomic_load(&is_drive_full_now))
		drive->f_bavail = 1000;
	return 0;
}

static void expect(int ok, const char *what) {
	if (ok) {
		printf("  ok      %s\n", what);
		return;
	}
	printf("  FAILED  %s\n", what);
	checks_failed++;
}

static void on_said(const char *text) {
	snprintf(last_said, sizeof(last_said), "%s", text);
}

static void one_block(void) {
	static int32_t receiver[BLOCK];
	static int32_t microphone[BLOCK];
	static int32_t speaker[BLOCK];
	struct audio_block block = { receiver, microphone, speaker, sent_block, BLOCK };
	int i;

	for (i = 0; i < BLOCK; i++) {
		receiver[i] = (int32_t)(2.0e7 * sin(if_phase));
		microphone[i] = (int32_t)(STANDING_LEVEL + MIC_LEVEL * sin(mic_phase));
		if_phase = fmod(if_phase + 2 * M_PI * (if_hz + HEARD_HZ) / AUDIO_RATE_HZ, 2 * M_PI);
		mic_phase = fmod(mic_phase + 2 * M_PI * mic_hz / AUDIO_RATE_HZ, 2 * M_PI);
	}
	hw_stand_in_block(&block);
	sent_power = 0;
	speaker_power = 0;
	for (i = 0; i < BLOCK; i++) {
		sent_power += (double)sent_block[i] * sent_block[i] / BLOCK;
		speaker_power += (double)speaker[i] * speaker[i] / BLOCK;
	}
	if (sent_power > sent_peak)
		sent_peak = sent_power;
	test_ms += 1000 / BLOCKS_A_SECOND;
	recorder_poll((long)test_ms);
	follow_ptt((long)test_ms);
}

static void run(double seconds) {
	int blocks = (int)(seconds * BLOCKS_A_SECOND);

	while (blocks-- > 0) {
		one_block();
		// the worker has files to see to at a pace of its own
		usleep(1000);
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

// the clip's file is written by another thread
static void wait_for_the_drive(void) {
	int i;

	for (i = 0; i < SAVING_TAKES_MS; i++)
		usleep(200);
}

static double power_of_tone(const int32_t *at, int count, double hz) {
	double re = 0;
	double im = 0;
	int i;

	for (i = 0; i < count; i++) {
		re += at[i] * cos(2 * M_PI * hz * i / RATE);
		im += at[i] * sin(2 * M_PI * hz * i / RATE);
	}
	return 2 * (re * re + im * im) / count / count;
}

static double power_of_all(const int32_t *at, int count) {
	double sum = 0;
	int i;

	for (i = 0; i < count; i++)
		sum += (double)at[i] * at[i];
	return sum / count;
}

static int is_mostly(const int32_t *at, double hz) {
	int count = (int)RATE / 4;

	return power_of_tone(at, count, hz) > 0.9 * power_of_all(at, count)
		&& power_of_all(at, count) > 1000;
}

static int read_the_only_contact(char *name, int room) {
	char path[NAME_ROOM];
	struct dirent *entry;
	struct wav_file wav;
	DIR *dir = opendir(contacts);
	int found = 0;
	int count = -1;

	while (dir != NULL && (entry = readdir(dir)) != NULL) {
		if (strstr(entry->d_name, ".wav") == NULL)
			continue;
		found++;
		snprintf(name, room, "%s", entry->d_name);
		snprintf(path, sizeof(path), "%s/%s", contacts, entry->d_name);
	}
	if (dir != NULL)
		closedir(dir);
	if (found == 1 && wav_open(&wav, path) == 0) {
		count = wav_read(&wav, samples, FILE_MOST);
		wav_close(&wav);
	}
	return count;
}

static void a_contact(void) {
	char name[NAME_ROOM];
	double heard;
	double spoken;
	int count;

	printf("a contact: received, sent and received again\n");
	set("RECORD", "ON");
	run(2);
	ptt(1);
	run(2);
	expect(is("TX", "ON"), "the PTT keys the radio while a contact is recorded");
	ptt(0);
	run(2);
	set("RECORD", "OFF");
	wait_for_the_drive();
	count = read_the_only_contact(name, sizeof(name));
	printf("          %s, %d samples\n", name, count);
	expect(strstr(name, "kHz_USB.wav") != NULL, "its name says where the radio was");
	expect(abs(count - (int)(3 * (int)(2 * BLOCKS_A_SECOND) * BLOCK / 6)) <= 1,
		"it is as long as it was recorded for, to the sample");
	expect(recorder_samples_lost() == 0, "nothing was lost on the way to the drive");
	expect(is_mostly(samples + 16000, HEARD_HZ), "the first part is the receiver");
	expect(is_mostly(samples + 48000, MIC_HZ), "the second is the microphone");
	expect(is_mostly(samples + 80000, HEARD_HZ), "the third is the receiver again");
	heard = power_of_all(samples + 16000, 4000);
	spoken = power_of_all(samples + 48000, 4000);
	printf("          the receiver's rms is %.0f and the speech's %.0f\n", sqrt(heard), sqrt(spoken));
	printf("          the speech is %.1f dB from the receiver\n", 10 * log10(spoken / heard));
}

// the middle of the picture's points: a steady tone's are all alike but
// where the picture goes round
static int by_height(const void *a, const void *b) {
	return *(const uint8_t *)a - *(const uint8_t *)b;
}

static int picture_height(void) {
	uint8_t sorted[MODULATION_POINTS];

	modulation_line_fill();
	memcpy(sorted, client_modulation_line, sizeof(sorted));
	qsort(sorted, MODULATION_POINTS, 1, by_height);
	return sorted[MODULATION_POINTS / 2];
}

// the picture of a clip being taken against the one of the same speech sent
static void the_picture(void) {
	static const double tones[] = { 400, MIC_HZ, OTHER_MIC_HZ, 2600 };
	struct timespec began;
	struct timespec ended;
	double took_ms;
	int taken;
	int sent;
	unsigned i;

	printf("the picture of a clip being taken\n");
	expect(!is_envelope_shown(), "in receive it is the spectrum that is shown");
	for (i = 0; i < sizeof(tones) / sizeof(tones[0]); i++) {
		mic_hz = tones[i];
		set("CLIP", "REC");
		expect(is_envelope_shown() && picture_height() == 0, "it begins empty");
		run(0.6);
		taken = picture_height();
		set("CLIP", "IDLE");
		run(0.2);
		ptt(1);
		run(0.6);
		sent = picture_height();
		ptt(0);
		run(0.3);
		printf("          at %.0f Hz it is %d high, and %d when sent\n", mic_hz, taken, sent);
		expect(sent > 40 && sent < 250 && abs(taken - sent) <= 7, "as tall as when it is sent");
		wait_for_the_drive();
	}
	mic_hz = 100;
	set("CLIP", "REC");
	run(1);
	expect(picture_height() <= 6, "a hum is not shown, as it is not sent");
	mic_hz = MIC_HZ;
	run(1);
	clock_gettime(CLOCK_MONOTONIC, &began);
	modulation_line_fill();
	clock_gettime(CLOCK_MONOTONIC, &ended);
	took_ms = (ended.tv_sec - began.tv_sec) * 1e3 + (ended.tv_nsec - began.tv_nsec) / 1e6;
	printf("          a whole picture takes %.2f ms\n", took_ms);
	expect(took_ms < 10, "and does not hold up the radio");
	expect(is("TX", "OFF") && sent_power == 0, "and nothing is transmitted");
	set("CLIP", "IDLE");
	expect(!is_envelope_shown(), "then the spectrum is back");
	wait_for_the_drive();
}

static double power_live;

static void a_clip(void) {
	double clip;
	int blocks;
	int first;

	printf("a clip taken\n");
	expect(set("CLIP", "SEND") < 0 && is("TX", "OFF"), "with none there is nothing to send");
	expect(set("CLIP", "HEAR") < 0, "nor to hear");
	set("CLIP", "REC");
	run(1);
	expect(speaker_power == 0, "the speaker is silent meanwhile");
	ptt(1);
	run(1);
	expect(is("TX", "OFF"), "the PTT does not key the radio");
	set("CLIP", "IDLE");
	run(1);
	expect(is("TX", "OFF"), "nor when the clip is done and it is still held");
	expect(is("CLIP_SECONDS", "2"), "the clip is two seconds");
	expect(speaker_power > 0, "the receiver is heard again");
	ptt(0);
	run(0.5);

	printf("live speech, to measure by\n");
	ptt(1);
	run(1);
	power_live = sent_power;
	ptt(0);
	run(0.5);
	expect(is("TX", "OFF") && sent_power == 0, "the radio is back in receive");

	printf("the clip heard\n");
	set("CLIP", "HEAR");
	run(1);
	expect(is("TX", "OFF") && sent_power == 0, "without transmitting");
	expect(speaker_power > 0, "in the speaker");
	run(1.5);
	expect(is("CLIP", "IDLE"), "and it stops by itself");

	printf("the clip sent\n");
	mic_hz = OTHER_MIC_HZ;
	set("CLIP", "SEND");
	first = -1;
	for (blocks = 0; blocks < 94; blocks++) {
		one_block();
		if (first < 0 && sent_power > power_live / 4)
			first = blocks;
	}
	expect(is("TX", "ON") && is("CLIP", "SEND"), "keys the radio");
	clip = 10 * log10(sent_power / power_live);
	printf("          it is %.2f dB from live speech, and begins after %.0f ms\n", clip,
		first * 1000 / BLOCKS_A_SECOND);
	expect(fabs(clip) < 0.5, "as loud as live speech");
	expect(first >= 22 && first <= 26, "after the radio has stopped silencing the microphone");
	run(1.1);
	expect(is("TX", "ON"), "it is still sending near its end");
	run(0.5);
	expect(is("TX", "OFF") && is("CLIP", "IDLE") && sent_power == 0,
		"and at its end the radio is in receive");
	run(1);
	expect(is("TX", "OFF"), "and stays there");
	mic_hz = MIC_HZ;
}

static void stopping_a_clip(void) {
	int is_dropped = 0;
	int i;

	printf("a clip stopped\n");
	set("CLIP", "SEND");
	run(0.5);
	set("TX", "OFF");
	expect(is("CLIP", "IDLE"), "RX stops the clip");
	run(1);
	expect(is("TX", "OFF"), "and it does not key the radio again");

	set("CLIP", "SEND");
	run(0.5);
	set("CLIP", "IDLE");
	run(0.1);
	expect(is("TX", "OFF"), "stopping the clip ends the transmission");

	set("CLIP", "SEND");
	run(0.5);
	expect(is("TX", "ON"), "it is sending");
	set("MODE", "CW");
	run(1);
	expect(is("TX", "OFF") && is("CLIP", "IDLE"), "a change of mode ends it");
	set("MODE", "USB");

	set("CLIP", "SEND");
	run(0.5);
	set("BAND", "20M");
	run(1);
	expect(is("TX", "OFF") && is("CLIP", "IDLE"), "and so does a change of band");
	set("BAND", "40M");
	set("MODE", "USB");

	printf("the PTT during a clip\n");
	set("CLIP", "SEND");
	run(0.7);
	ptt(1);
	for (i = 0; i < 100; i++) {
		one_block();
		if (!is("TX", "ON") || sent_power < power_live / 100)
			is_dropped = 1;
	}
	expect(is("CLIP", "IDLE"), "stops the clip");
	expect(!is_dropped, "and the transmitter does not drop");
	expect(fabs(10 * log10(sent_power / power_live)) < 0.5, "the operator is live");
	ptt(0);
	run(0.3);
	expect(is("TX", "OFF"), "and letting it go ends the over");
}

static void what_is_refused(void) {
	static const char *const modes[] = { "CW", "FT8", "2TONE", "VOIP", "JTTY", NULL };
	char what[64];
	int i;

	printf("where a clip is not sent\n");
	for (i = 0; modes[i] != NULL; i++) {
		set("MODE", modes[i]);
		snprintf(what, sizeof(what), "in %s", modes[i]);
		expect(set("CLIP", "SEND") < 0 && set("CLIP", "REC") < 0, what);
		run(0.1);
		expect(is("TX", "OFF"), "and the radio is not keyed");
	}
	set("MODE", "USB");
	ptt(1);
	run(0.2);
	expect(is("TX", "ON") && set("CLIP", "SEND") < 0 && set("CLIP", "REC") < 0
		&& set("LISTEN", "a.wav") < 0, "nor anything begun while the radio transmits");
	ptt(0);
	run(0.2);
	expect(set("LISTEN", "../voice_clip.wav") < 0, "a file outside the folder is not played");
	expect(set("CLIP_SECONDS", "9") < 0, "the clip's length is not set from outside");
}

static void the_limit(void) {
	printf("the limit to a transmission\n");
	set("CLIP", "SEND");
	run(0.5);
	test_ms += TX_LIMIT_MS;
	one_block();
	expect(is("TX", "OFF") && is("CLIP", "IDLE"), "holds for a clip");
	run(0.5);
	expect(is("TX", "OFF"), "and it does not begin again");
}

static void too_short(void) {
	printf("a slip of the finger\n");
	last_said[0] = 0;
	set("CLIP", "REC");
	run(0.2);
	set("CLIP", "IDLE");
	expect(is("CLIP_SECONDS", "2") && last_said[0] != 0, "leaves the clip there was, and is told");
}

static void a_recording_listened_to(void) {
	char name[NAME_ROOM];

	printf("a recording listened to\n");
	read_the_only_contact(name, sizeof(name));
	expect(set("LISTEN", name) == 0, "it is begun");
	wait_for_the_drive();
	run(1);
	expect(speaker_power > 0 && is("LISTEN", name) && is("TX", "OFF"), "it is heard, not sent");
	run(6);
	expect(is("LISTEN", ""), "and stops at its end");
	last_said[0] = 0;
	set("LISTEN", "nothing_there.wav");
	wait_for_the_drive();
	run(0.5);
	expect(is("LISTEN", "") && last_said[0] != 0, "one that is not there is told of");
}

static void in_rade(void) {
	int blocks;

	printf("in RADE1, whose over has an end of its own\n");
	set("MODE", "RADE1");
	run(0.2);
	set("CLIP", "SEND");
	sent_peak = 0;
	for (blocks = 0; blocks < 230; blocks++) {
		one_block();
		usleep(10667);
	}
	expect(is("CLIP", "IDLE"), "the clip has been given to the codec");
	expect(sent_peak > 0, "a signal was sent");
	for (blocks = 0; blocks < 200 && is("TX", "ON"); blocks++) {
		one_block();
		usleep(10667);
	}
	expect(blocks > 0, "the radio went on until the end of the over had gone");
	expect(is("TX", "OFF"), "and then to receive");
	set("MODE", "USB");
}

static int contacts_there(void) {
	struct dirent *entry;
	DIR *dir = opendir(contacts);
	int found = 0;

	while (dir != NULL && (entry = readdir(dir)) != NULL)
		found += strstr(entry->d_name, ".wav") != NULL;
	if (dir != NULL)
		closedir(dir);
	return found;
}

static void a_long_contact(void) {
	int before = contacts_there();

	printf("a contact longer than a file\n");
	set("RECORD", "ON");
	run(1);
	test_ms += 60 * 60 * 1000;
	run(1);
	expect(is("RECORD", "ON"), "goes on");
	set("RECORD", "OFF");
	wait_for_the_drive();
	expect(contacts_there() == before + 2, "in a second file");
	expect(recorder_samples_lost() == 0, "with nothing lost between the two");
}

static void a_drive_that_stalls(void) {
	struct timespec began;
	struct timespec ended;
	double took_ms;
	int i;

	printf("a drive that stalls\n");
	set("RECORD", "ON");
	atomic_store(&is_drive_stalled, 1);
	run(5.5);
	// the sound here goes by faster than it would, and the real drive under
	// the test may be slow: the recorder's thread is waited for
	for (i = 0; i < DRIVE_WAITED_MS && !atomic_load(&is_writer_held); i++)
		usleep(1000);
	expect(atomic_load(&is_writer_held), "holds up the thread that writes");
	for (i = 0; i < 6 * 94; i++)
		one_block();
	expect(recorder_samples_lost() == 0, "for six seconds loses nothing");
	clock_gettime(CLOCK_MONOTONIC, &began);
	for (i = 0; i < 6 * 94; i++)
		one_block();
	clock_gettime(CLOCK_MONOTONIC, &ended);
	took_ms = (ended.tv_sec - began.tv_sec) * 1e3 + (ended.tv_nsec - began.tv_nsec) / 1e6;
	printf("          a block took %.2f ms of its 10.67\n", took_ms / (6 * 94));
	expect(recorder_samples_lost() > 0, "for longer, what is lost is counted");
	expect(took_ms / (6 * 94) < 5, "and the sound is not held up");
	atomic_store(&is_drive_stalled, 0);
	wait_for_the_drive();
	atomic_store(&is_drive_full_now, 1);
	last_said[0] = 0;
	run(6);
	for (i = 0; i < DRIVE_WAITED_MS && is("RECORD", "ON"); i++) {
		usleep(1000);
		recorder_poll((long)test_ms);
	}
	expect(is("RECORD", "OFF") && last_said[0] != 0, "a full one ends the recording, and is told");
	atomic_store(&is_drive_full_now, 0);
}

static void after_a_restart(void) {
	struct wav_file wav;

	printf("the clip's file\n");
	wait_for_the_drive();
	expect(wav_open(&wav, clip_file) == 0 && wav.sample_bytes == 3
		&& wav.samples / 16000 == 1 + (wav.samples >= 32000), "it is there, for the next start");
	wav_close(&wav);

	recorder_close();
	wav_create(&wav, clip_file, 16000, 3);
	wav_write(&wav, samples, 5 * 16000);
	wav_close(&wav);
	expect(recorder_open(contacts, clip_file) == 0 && is("CLIP_SECONDS", "5"),
		"and is taken up when the radio starts");
}

static void a_drive_that_fails(void) {
	printf("a folder that cannot be written\n");
	last_said[0] = 0;
	snprintf(contacts, sizeof(contacts), "/proc/nowhere");
	recorder_use_folder(contacts);
	set("RECORD", "ON");
	wait_for_the_drive();
	run(0.2);
	expect(is("RECORD", "OFF") && last_said[0] != 0, "ends the recording, and is told");
}

int main(int argc, char **argv) {
	const char *radio = "sbitxv3";
	char command[128];

	if (mkdtemp(test_folder) == NULL)
		return 1;
	snprintf(contacts, sizeof(contacts), "%s/recordings", test_folder);
	snprintf(clip_file, sizeof(clip_file), "%s/clip.wav", test_folder);
	if (argc > 1)
		radio = argv[1];
	if (board_find(radio) == NULL) {
		printf("there is no radio %s\n", radio);
		return 1;
	}
	printf("as a radio of the kind %s\n", radio);
	if_hz = board_find(radio)->centre_bin * BIN_HZ;
	hw_stand_in_radio(radio);
	if (setup() < 0)
		return 1;
	radio_open();
	control_register(&voip_tx);
	recorder_on_say(on_said);
	expect(recorder_open(contacts, clip_file) == 0, "the recorder opens");
	control_on_change(on_control_changed);
	set("MODE", "USB");
	run(1.5);

	a_contact();
	a_clip();
	stopping_a_clip();
	the_picture();
	what_is_refused();
	the_limit();
	too_short();
	a_recording_listened_to();
	in_rade();
	a_long_contact();
	a_drive_that_stalls();
	after_a_restart();
	a_drive_that_fails();
	recorder_close();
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
