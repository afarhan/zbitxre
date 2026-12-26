// SPDX-License-Identifier: GPL-3.0-or-later
//
// recorder.c — a contact recorded, both sides of it, and a voice clip
// recorded, heard and transmitted.
//
// Asked for by KK4DAS on 26 December 2026. The idea of a button that records
// a contact is sbitx's; none of its code is here. The clip is new.
//
// THE CONTROLS
//
// They are in the group RECORDER, and any client may set them:
//
//   RECORD        OFF or ON. While ON, what the speaker is given goes into a
//                 file as the radio receives, and the microphone as it sends
//                 speech, the one after the other: both sides of a contact in
//                 one file. It goes on through a change of mode or band.
//   CLIP          IDLE, REC, HEAR or SEND: what is being done with the one
//                 voice clip there is. REC takes the microphone, HEAR plays
//                 the clip in the speaker, and SEND transmits it. Each goes
//                 back to IDLE when it is done, and IDLE stops it.
//   CLIP_SECONDS  how long the clip is, and 0 when there is none.
//   LISTEN        the name of a file in the folder of recordings, which is
//                 played in the speaker. Set to nothing, it stops.
//
// Only the clip can be transmitted. A recorded contact is another station's
// voice, and there is no control that would put it on the air.
//
// THE FILES
//
// A contact is data/recordings/20261226_143012_14249kHz_USB.wav: when it
// began, in UTC, and where the radio then was. It is one channel of 16 bits
// at 16000 a second, 115 MB an hour; nothing the radio receives is above 5
// kHz. A new file is begun every hour, with nothing lost between the two.
// Recording stops, and the radio says so, when less than 1 GB is free.
//
// The clip is data/voice_clip.wav, at 24 bits, so that however low MIC is set
// nothing of it is lost and however high, the sound card overloads first. A
// new clip takes the place of the old when it is finished, in memory and then
// in the file, which is written beside the old one and renamed. One shorter
// than half a second is a slip of the finger, and the old clip is kept.
//
// HOW LOUD
//
// The clip is sent as it came from the microphone, after MIC, and so is sent
// as loud as live speech was with MIC where it was when the clip was made.
//
// In a contact, the receiver is put at rtp_audio.c's level, eight times what
// the speaker is given, where its peaks come to some 40 percent. Speech is
// put at rtp_voip.c's level for the microphone, where speech that drives the
// transmitter as hard as it is known to take cleanly also peaks at 40
// percent. That was reckoned and not yet heard. Speech has been seen at three
// times full scale, so what would go over is turned down, at once, and let up
// again over a fifth of a second.
//
// The sound card's microphone input stands some way off nought, and joining
// it to the receiver would be heard as a thump. What it is off by is taken
// away, slowly enough that no voice is touched.
//
// TRANSMITTING THE CLIP
//
// This file does not key the transmitter. recorder_is_sending_clip() says
// that there is a clip to send, and the radio program, tools/sdr.c, treats it
// as the PTT being held: so an over of a clip ends as any other does, RADE's
// end of an over included, and no transmission runs past the limit there is.
// If the PTT is pressed in the middle, the clip stops and the operator is
// live, and the transmitter does not drop.
//
// core_sdr.c silences the microphone for the first 213 ms of an SSB or AM
// transmission, so the clip begins START_AFTER into it. It is over
// END_AFTER after its last sample, by when that has left the sound card.
//
// Until the radio is seen to be back in receive the clip is not begun again.
//
// WHILE THE CLIP IS RECORDED
//
// The speaker is silent, or the band would be in the clip. The PTT does not
// key the radio: some microphones are live only while it is held, and the
// operator then has to hold it. It is the radio's own microphone that is
// taken; speech from afar comes only while the radio transmits.
//
// So that the operator sees that there is speech, and how strong, the radio
// program shows its envelope where the spectrum was, as it does when speech
// is sent: KK4DAS asked for it. recorder_clip_envelope() works it out, from
// the clip as it grows and in the thread that asks. The speech is kept to the
// 300 to 3000 Hz that the transmitter sends, and drawn to the scale of USB and
// LSB, so that a clip looks when it is made as it will when it is sent. In AM
// and RADE it is still the speech that is drawn, and not the carrier or
// RADE's signal, which say little of how one speaks.
//
// WHO DOES WHAT
//
// Three threads. The audio thread calls recorder_microphone(),
// recorder_heard() and recorder_speaker() with each block. They change the
// sound between the radio's 96000 samples a second and the files' 16000, and
// put it in memory or take it from there, and wait for nothing.
//
// The thread that owns the controls has the rest of recorder.h. It never
// touches a file either, but for reading the clip as the radio starts: a
// write to the owner's drive has been seen to take half a second, and the
// PTT is looked at by that thread.
//
// The third, here, does nothing but files. It is told what to do in a short
// queue of orders. The ring from the audio thread holds eight seconds, for
// when the drive stalls; what does not fit is lost, and counted.
//
// The clip is in one of two buffers, so that a new one can be taken while the
// last is still there. A new one is not begun while the last is being
// written, which takes a moment.

#include <math.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <sys/stat.h>
#include <sys/statvfs.h>

#include "control.h"
#include "modem.h"
#include "recorder.h"
#include "wav_file.h"

#define RATE_RADIO_HZ 96000
#define STEP (RATE_RADIO_HZ / RECORDER_RATE_HZ)
#define TAPS 96
#define TAPS_A_PHASE (TAPS / STEP)
#define CUTOFF_HZ 6500.0
#define HAMMING_A 0.54
#define HAMMING_B 0.46
#define MS_PER_SECOND 1000

#define CLIP_SAMPLES (RECORDER_CLIP_MOST_S * RECORDER_RATE_HZ)
#define CLIP_LEAST_SAMPLES (RECORDER_RATE_HZ / 2)
#define CLIP_BYTES 3
#define CLIP_BUFFERS 2
#define CLIP_MOST 8388607.0f
#define MIC_A_CLIP_SAMPLE 128.0f

// the envelope. ENVELOPE_FULL is the speech, as a clip has it, that fills the
// picture in USB: tests/test_recorder.c holds the two pictures together
#define ENVELOPE_TAPS 171
#define ENVELOPE_KAISER (5.0 * M_PI)
#define ENVELOPE_LOW_HZ 300.0
#define ENVELOPE_HIGH_HZ 3000.0
#define ENVELOPE_SAMPLES_A_POINT (RECORDER_RATE_HZ / 2000)
#define ENVELOPE_EVERY 2
#define ENVELOPE_FULL 1.526e6f
#define ENVELOPE_HIGHEST 255

#define CONTACT_BYTES 2
#define CONTACT_MOST 32000.0f
#define SPEAKER_A_SAMPLE 8192.0f
#define MIC_A_SAMPLE 6553.6f
#define LET_UP_A_SAMPLE (1.0f / (RECORDER_RATE_HZ / 5))
// how fast the microphone's standing level is followed: some 10 Hz
#define LEVEL_FOLLOWED (2.0f * (float)M_PI * 10.0f / RATE_RADIO_HZ)

#define CONTACT_RING 131072
#define LISTEN_RING 32768
#define LISTEN_LEAST 4000
#define PIECE 2048

#define START_AFTER (RATE_RADIO_HZ / 1000 * 250)
#define END_AFTER (RATE_RADIO_HZ / 1000 * 60)

#define SAME_NAME_WITHIN_S 60
#define FILE_LASTS_MS (60 * 60 * 1000L)
#define SETTLED_EVERY (5 * RECORDER_RATE_HZ)
#define FREE_AT_LEAST (1000ULL * 1000 * 1000)
#define WORKER_LOOKS_EVERY_NS 20000000
#define ORDERS 16
#define PATH_ROOM 256
#define SAID_ROOM 80
#define HZ_PER_KHZ 1000
#define FOLDER_MODE 0755

enum job {
	NOTHING,
	TAKE_CLIP,
	SEND_CLIP,
	HEAR_CLIP,
	PLAY_FILE,
};

enum order_kind {
	BEGIN_CONTACT,
	END_CONTACT,
	SAVE_CLIP,
	BEGIN_LISTEN,
	END_LISTEN,
};

struct order {
	enum order_kind kind;
	char path[PATH_ROOM];
	unsigned at;
	const int32_t *samples;
	int count;
};

// what the worker found, for the poll to say
enum trouble {
	NO_TROUBLE,
	CANNOT_WRITE,
	DRIVE_FULL,
	CLIP_NOT_SAVED,
	CANNOT_READ,
};

static float taps_down[TAPS];
static float taps_up[STEP][TAPS_A_PHASE];

// from 96000 samples a second down to 16000
struct down {
	float history[TAPS];
	int at;
	int until_kept;
};

// and up again
struct up {
	float history[TAPS_A_PHASE];
	int at;
	int phase;
};

static char folder[PATH_ROOM];
static char clip_path[PATH_ROOM];
static void (*say)(const char *text);
static int is_open;

// the clip: the buffer in use is the control thread's to change, and only
// while the audio thread has no job with it
static int32_t clip_buffers[CLIP_BUFFERS][CLIP_SAMPLES];
static atomic_int clip_in_use;
static atomic_int clip_count;
static atomic_int taken_count;
static atomic_int is_clip_being_saved;

// what the audio thread is to do; each job has a number of its own, by which
// it sees that a job is new, and says that it has done it
static atomic_int job;
static atomic_uint job_number;
static atomic_uint job_done;

// the audio thread's
static struct down clip_down;
static struct down contact_down;
static struct up job_up;
static unsigned job_seen;
static int job_at;
static int frames_sent;
static int frames_over;
static int is_file_begun;
static float mic_level;
static int is_mic_level_known;
static int was_speech;
static int was_recording;
static float turned_down = 1.0f;

// the contact, from the audio thread to the worker
static int16_t contact_ring[CONTACT_RING];
static atomic_uint contact_put;
static atomic_uint contact_taken;
static atomic_int is_recording;
static atomic_long samples_lost;

// a recording listened to, from the worker to the audio thread
static int16_t listen_ring[LISTEN_RING];
static atomic_uint listen_put;
static atomic_uint listen_taken;
static atomic_int is_listen_ready;
static atomic_int is_listen_ended;

// the worker
static pthread_t worker;
static atomic_int is_quitting;
static pthread_mutex_t orders_lock = PTHREAD_MUTEX_INITIALIZER;
static struct order orders[ORDERS];
static int order_count;
static atomic_int trouble;

// the control thread's
static long file_began_ms;
static long poll_ms;
static float taps_in_phase[ENVELOPE_TAPS];
static float taps_in_quadrature[ENVELOPE_TAPS];
static uint8_t envelope[RECORDER_ENVELOPE_POINTS];
static int envelope_points_made;

/* the filters */

static void make_filters(void) {
	double centre = (TAPS - 1) / 2.0;
	double wide = 2.0 * CUTOFF_HZ / RATE_RADIO_HZ;
	double tap[TAPS];
	double sum = 0;
	double phase_sum[STEP];
	double x;
	int i;

	memset(phase_sum, 0, sizeof(phase_sum));
	for (i = 0; i < TAPS; i++) {
		x = i - centre;
		tap[i] = sin(M_PI * wide * x) / (M_PI * x)
			* (HAMMING_A - HAMMING_B * cos(2.0 * M_PI * i / (TAPS - 1)));
		sum += tap[i];
		phase_sum[i % STEP] += tap[i];
	}
	for (i = 0; i < TAPS; i++) {
		taps_down[i] = (float)(tap[i] / sum);
		taps_up[i % STEP][i / STEP] = (float)(tap[i] / phase_sum[i % STEP]);
	}
}

static double bessel_i0(double z) {
	double term = 1;
	double sum = 1;
	int k;

	for (k = 1; k < 60; k++) {
		term *= (z / 2.0 / k) * (z / 2.0 / k);
		sum += term;
	}
	return sum;
}

// a filter that passes speech as the transmitter does, and only its positive
// frequencies, so that what comes out is as long as the speech is strong. It
// is as long as the transmitter's and has its window, dsp/filter.c's, so that
// it falls away at 300 and 3000 Hz just as that does
static void make_envelope_filter(void) {
	double half_width = (ENVELOPE_HIGH_HZ - ENVELOPE_LOW_HZ) / 2.0 / RECORDER_RATE_HZ;
	double middle = (ENVELOPE_HIGH_HZ + ENVELOPE_LOW_HZ) / 2.0 / RECORDER_RATE_HZ;
	double from_middle;
	double tap;
	int x;
	int i;

	for (i = 0; i < ENVELOPE_TAPS; i++) {
		x = i - ENVELOPE_TAPS / 2;
		tap = 2.0 * half_width;
		if (x != 0)
			tap = sin(2.0 * M_PI * half_width * x) / (M_PI * x);
		// twice, for the half that the negative frequencies had
		from_middle = 2.0 * x / (ENVELOPE_TAPS - 1);
		tap *= 2.0 * bessel_i0(ENVELOPE_KAISER * sqrt(1.0 - from_middle * from_middle))
			/ bessel_i0(ENVELOPE_KAISER);
		taps_in_phase[i] = (float)(tap * cos(2.0 * M_PI * middle * x));
		taps_in_quadrature[i] = (float)(tap * sin(2.0 * M_PI * middle * x));
	}
}

static void down_restart(struct down *d) {
	memset(d, 0, sizeof(*d));
	d->until_kept = STEP;
}

static int down_take(struct down *d, float sample, float *kept) {
	float sum = 0;
	int at;
	int i;

	d->history[d->at] = sample;
	d->at++;
	if (d->at == TAPS)
		d->at = 0;
	d->until_kept--;
	if (d->until_kept > 0)
		return 0;
	d->until_kept = STEP;
	at = d->at;
	for (i = 0; i < TAPS; i++) {
		sum += taps_down[i] * d->history[at];
		at++;
		if (at == TAPS)
			at = 0;
	}
	*kept = sum;
	return 1;
}

static int up_wants(const struct up *u) {
	return u->phase == 0;
}

static void up_put(struct up *u, float sample) {
	u->at++;
	if (u->at == TAPS_A_PHASE)
		u->at = 0;
	u->history[u->at] = sample;
}

static float up_next(struct up *u) {
	float sum = 0;
	int at = u->at;
	int i;

	for (i = 0; i < TAPS_A_PHASE; i++) {
		sum += taps_up[u->phase][i] * u->history[at];
		at--;
		if (at < 0)
			at = TAPS_A_PHASE - 1;
	}
	u->phase++;
	if (u->phase == STEP)
		u->phase = 0;
	return sum;
}

/* the audio thread */

static float held_to(float sample, float most) {
	if (sample > most)
		return most;
	if (sample < -most)
		return -most;
	return sample;
}

static void follow_mic_level(const int32_t *microphone, int frames) {
	double sum = 0;
	int i;

	if (is_mic_level_known)
		return;
	for (i = 0; i < frames; i++)
		sum += microphone[i];
	mic_level = (float)(sum / frames);
	is_mic_level_known = 1;
}

static float without_level(int32_t sample) {
	float off = (float)sample - mic_level;

	mic_level += off * LEVEL_FOLLOWED;
	return off;
}

static enum job job_now(void) {
	unsigned number = atomic_load(&job_number);

	if (number != job_seen) {
		job_seen = number;
		job_at = 0;
		frames_sent = 0;
		frames_over = 0;
		is_file_begun = 0;
		is_mic_level_known = 0;
		memset(&job_up, 0, sizeof(job_up));
		down_restart(&clip_down);
	}
	if (atomic_load(&job_done) == number)
		return NOTHING;
	return (enum job)atomic_load(&job);
}

static void take_clip(const int32_t *microphone, int frames) {
	int32_t *samples = clip_buffers[!atomic_load(&clip_in_use)];
	float kept;
	int i;

	follow_mic_level(microphone, frames);
	for (i = 0; i < frames && job_at < CLIP_SAMPLES; i++) {
		if (!down_take(&clip_down, without_level(microphone[i]) / MIC_A_CLIP_SAMPLE, &kept))
			continue;
		samples[job_at] = (int32_t)lrintf(held_to(kept, CLIP_MOST));
		job_at++;
	}
	atomic_store(&taken_count, job_at);
	if (job_at == CLIP_SAMPLES)
		atomic_store(&job_done, job_seen);
}

// the clip's next sample at the radio's rate, and silence once it is over
static float clip_next(void) {
	const int32_t *samples = clip_buffers[atomic_load(&clip_in_use)];
	float sample = 0;

	if (up_wants(&job_up)) {
		if (job_at < atomic_load(&clip_count)) {
			sample = (float)samples[job_at];
			job_at++;
		}
		up_put(&job_up, sample);
	}
	if (job_at >= atomic_load(&clip_count))
		frames_over++;
	return up_next(&job_up);
}

static void send_clip(int32_t *microphone, int frames) {
	int i;

	for (i = 0; i < frames; i++) {
		microphone[i] = 0;
		frames_sent++;
		if (frames_sent > START_AFTER)
			microphone[i] = (int32_t)(clip_next() * MIC_A_CLIP_SAMPLE);
	}
	if (frames_over > END_AFTER)
		atomic_store(&job_done, job_seen);
}

// a block from the microphone, which the clip is taken from, or put into in
// the microphone's place. Nothing but the clip is sent once SEND has keyed
// the radio
void recorder_microphone(int32_t *microphone, int frames, int is_transmitting) {
	enum job now = job_now();

	if (now == TAKE_CLIP)
		take_clip(microphone, frames);
	if (now == SEND_CLIP && is_transmitting)
		send_clip(microphone, frames);
}

static void put_in_contact(float sample) {
	unsigned put = atomic_load(&contact_put);
	float loud = fabsf(sample);

	turned_down += LET_UP_A_SAMPLE;
	if (turned_down > 1.0f)
		turned_down = 1.0f;
	if (loud * turned_down > CONTACT_MOST)
		turned_down = CONTACT_MOST / loud;
	if (put - atomic_load(&contact_taken) >= CONTACT_RING) {
		atomic_fetch_add(&samples_lost, 1);
		return;
	}
	contact_ring[put % CONTACT_RING] = (int16_t)lrintf(sample * turned_down);
	atomic_store(&contact_put, put + 1);
}

// a block of what the operator hears, or of the speech going out
void recorder_heard(const int32_t *samples, int frames, int is_speech) {
	float sample;
	float kept;
	int i;

	if (!atomic_load(&is_recording)) {
		was_recording = 0;
		return;
	}
	if (!was_recording) {
		was_recording = 1;
		was_speech = 0;
		turned_down = 1.0f;
		down_restart(&contact_down);
	}
	if (is_speech && !was_speech)
		is_mic_level_known = 0;
	was_speech = is_speech;
	if (is_speech)
		follow_mic_level(samples, frames);
	for (i = 0; i < frames; i++) {
		if (is_speech)
			sample = without_level(samples[i]) / MIC_A_SAMPLE;
		else
			sample = (float)samples[i] / SPEAKER_A_SAMPLE;
		if (down_take(&contact_down, sample, &kept))
			put_in_contact(kept);
	}
}

// silence until the worker has the file that was asked for, and not the last
static float file_next(void) {
	int is_ready = atomic_load(&is_listen_ready);
	unsigned taken = atomic_load(&listen_taken);
	unsigned waiting = atomic_load(&listen_put) - taken;
	int is_ended = atomic_load(&is_listen_ended);
	float sample = 0;

	if (up_wants(&job_up)) {
		if (is_ready && (waiting >= LISTEN_LEAST || is_ended))
			is_file_begun = 1;
		if (is_ready && is_file_begun && waiting > 0) {
			sample = listen_ring[taken % LISTEN_RING];
			atomic_store(&listen_taken, taken + 1);
		}
		up_put(&job_up, sample);
	}
	if (is_ready && is_ended && atomic_load(&listen_put) == atomic_load(&listen_taken))
		frames_over++;
	return up_next(&job_up);
}

// a block for the speaker: silence while the clip is recorded, and the clip
// or a recording in the receiver's place while one is played
void recorder_speaker(int32_t *speaker, int frames) {
	enum job now = job_now();
	int i;

	if (now == TAKE_CLIP)
		memset(speaker, 0, frames * sizeof(int32_t));
	if (now != HEAR_CLIP && now != PLAY_FILE)
		return;
	for (i = 0; i < frames; i++) {
		if (now == HEAR_CLIP)
			speaker[i] = (int32_t)(clip_next() * MIC_A_CLIP_SAMPLE / MIC_A_SAMPLE
				* SPEAKER_A_SAMPLE);
		else
			speaker[i] = (int32_t)(file_next() * SPEAKER_A_SAMPLE);
	}
	if (frames_over > END_AFTER)
		atomic_store(&job_done, job_seen);
}

/* the worker, which has the files */

static int give_order(enum order_kind kind, const char *path, unsigned at,
		const int32_t *samples, int count) {
	struct order *o;
	int is_room;

	pthread_mutex_lock(&orders_lock);
	is_room = order_count < ORDERS;
	if (is_room) {
		o = &orders[order_count++];
		o->kind = kind;
		snprintf(o->path, sizeof(o->path), "%s", path);
		o->at = at;
		o->samples = samples;
		o->count = count;
	}
	pthread_mutex_unlock(&orders_lock);
	return is_room;
}

static int next_order(struct order *o) {
	int is_one;

	pthread_mutex_lock(&orders_lock);
	is_one = order_count > 0;
	if (is_one) {
		*o = orders[0];
		order_count--;
		memmove(orders, orders + 1, order_count * sizeof(orders[0]));
	}
	pthread_mutex_unlock(&orders_lock);
	return is_one;
}

static int is_drive_full(void) {
	struct statvfs drive;

	if (statvfs(folder, &drive) < 0)
		return 0;
	return (unsigned long long)drive.f_bavail * drive.f_frsize < FREE_AT_LEAST;
}

// what is in the ring up to a place in it goes into the file. A file that
// cannot be written is closed, and the ring emptied all the same
static void write_contact(struct wav_file *wav, unsigned until, long *settled_at) {
	int32_t piece[PIECE];
	unsigned taken = atomic_load(&contact_taken);
	int count;
	int i;

	while (taken != until) {
		count = PIECE;
		if (until - taken < PIECE)
			count = (int)(until - taken);
		for (i = 0; i < count; i++)
			piece[i] = contact_ring[(taken + i) % CONTACT_RING];
		taken += count;
		atomic_store(&contact_taken, taken);
		if (wav->file == NULL)
			continue;
		if (wav_write(wav, piece, count) < 0) {
			atomic_store(&trouble, CANNOT_WRITE);
			wav_close(wav);
		}
	}
	if (wav->file == NULL || wav->samples - *settled_at < SETTLED_EVERY)
		return;
	*settled_at = wav->samples;
	if (wav_settle(wav) < 0) {
		atomic_store(&trouble, CANNOT_WRITE);
		wav_close(wav);
	}
	else if (is_drive_full()) {
		atomic_store(&trouble, DRIVE_FULL);
		wav_close(wav);
	}
}

static void save_clip(const struct order *o) {
	char beside[PATH_ROOM + 8];
	struct wav_file wav;
	int is_saved;

	snprintf(beside, sizeof(beside), "%s.new", o->path);
	is_saved = wav_create(&wav, beside, RECORDER_RATE_HZ, CLIP_BYTES) == 0;
	if (is_saved && wav_write(&wav, o->samples, o->count) < 0)
		is_saved = 0;
	if (wav_close(&wav) < 0)
		is_saved = 0;
	if (is_saved && rename(beside, o->path) < 0)
		is_saved = 0;
	if (!is_saved) {
		remove(beside);
		atomic_store(&trouble, CLIP_NOT_SAVED);
	}
	atomic_store(&is_clip_being_saved, 0);
}

static void fill_listen(struct wav_file *wav) {
	int32_t piece[PIECE];
	unsigned put = atomic_load(&listen_put);
	int got;
	int i;

	while (wav->file != NULL
			&& LISTEN_RING - (put - atomic_load(&listen_taken)) >= PIECE) {
		got = wav_read(wav, piece, PIECE);
		for (i = 0; i < got; i++) {
			if (wav->sample_bytes == CLIP_BYTES)
				piece[i] /= 256;
			listen_ring[(put + i) % LISTEN_RING] = (int16_t)piece[i];
		}
		put += got;
		atomic_store(&listen_put, put);
		if (got < PIECE) {
			wav_close(wav);
			atomic_store(&is_listen_ended, 1);
		}
	}
}

static void *work(void *unused) {
	struct timespec pause = { 0, WORKER_LOOKS_EVERY_NS };
	struct wav_file contact;
	struct wav_file listened;
	struct order o;
	long settled_at = 0;
	int is_last;

	(void)unused;
	memset(&contact, 0, sizeof(contact));
	memset(&listened, 0, sizeof(listened));
	for (;;) {
		is_last = atomic_load(&is_quitting);
		while (next_order(&o)) {
			if (o.kind == BEGIN_CONTACT) {
				// what is left in the ring from before is let go
				atomic_store(&contact_taken, o.at);
				settled_at = 0;
				if (is_drive_full())
					atomic_store(&trouble, DRIVE_FULL);
				else if (wav_create(&contact, o.path, RECORDER_RATE_HZ, CONTACT_BYTES) < 0)
					atomic_store(&trouble, CANNOT_WRITE);
			}
			if (o.kind == END_CONTACT) {
				write_contact(&contact, o.at, &settled_at);
				if (wav_close(&contact) < 0)
					atomic_store(&trouble, CANNOT_WRITE);
			}
			if (o.kind == SAVE_CLIP)
				save_clip(&o);
			if (o.kind == BEGIN_LISTEN) {
				wav_close(&listened);
				atomic_store(&listen_taken, atomic_load(&listen_put));
				atomic_store(&is_listen_ended, 0);
				if (wav_open(&listened, o.path) < 0 || listened.rate_hz != RECORDER_RATE_HZ) {
					wav_close(&listened);
					atomic_store(&trouble, CANNOT_READ);
					atomic_store(&is_listen_ended, 1);
				}
				atomic_store(&is_listen_ready, 1);
			}
			if (o.kind == END_LISTEN)
				wav_close(&listened);
		}
		if (contact.file != NULL)
			write_contact(&contact, atomic_load(&contact_put), &settled_at);
		fill_listen(&listened);
		if (is_last)
			break;
		nanosleep(&pause, NULL);
	}
	wav_close(&contact);
	wav_close(&listened);
	return NULL;
}

/* the controls */

static void tell(const char *text) {
	if (say != NULL)
		say(text);
}

static int is_on(const char *name) {
	const char *value = control_get(name);

	return value != NULL && !strcmp(value, "ON");
}

static int is_clip(const char *what) {
	return !strcmp(control_get("CLIP"), what);
}

static void begin_job(enum job what) {
	atomic_store(&job, what);
	atomic_fetch_add(&job_number, 1);
}

static void end_job(void) {
	atomic_store(&job_done, atomic_load(&job_number));
}

static int is_job_done(void) {
	return atomic_load(&job_done) == atomic_load(&job_number);
}

// whether the mode in use carries speech over the air: VOIP is spoken too,
// but sends nothing, and FT8 sends but is not spoken
static int is_mode_spoken(void) {
	const struct modem *m = modem_find(control_get("MODE"));

	return m != NULL && m->is_spoken && m->tx != NULL;
}

static void tell_clip_seconds(void) {
	char seconds[CONTROL_VALUE_MAX];

	snprintf(seconds, sizeof(seconds), "%d",
		(atomic_load(&clip_count) + RECORDER_RATE_HZ - 1) / RECORDER_RATE_HZ);
	control_update("CLIP_SECONDS", seconds);
}

// what was taken from the microphone becomes the clip
static void keep_taken_clip(void) {
	int count = atomic_load(&taken_count);
	int buffer = !atomic_load(&clip_in_use);

	if (count < CLIP_LEAST_SAMPLES) {
		tell("too short for a clip: the one before is kept");
		return;
	}
	atomic_store(&clip_count, 0);
	atomic_store(&clip_in_use, buffer);
	atomic_store(&clip_count, count);
	atomic_store(&is_clip_being_saved, 1);
	if (!give_order(SAVE_CLIP, clip_path, 0, clip_buffers[buffer], count)) {
		atomic_store(&is_clip_being_saved, 0);
		tell("the clip could not be saved");
	}
	tell_clip_seconds();
}

static void stop_what_is_done(void) {
	end_job();
	if (is_clip("REC"))
		keep_taken_clip();
}

static void stop_listening(void) {
	if (control_get("LISTEN")[0] == 0)
		return;
	end_job();
	give_order(END_LISTEN, "", 0, NULL, 0);
	control_update("LISTEN", "");
}

static int apply_clip(struct control *c, const char *value, char *why, int room) {
	(void)c;
	if (!strcmp(value, "IDLE")) {
		stop_what_is_done();
		return 0;
	}
	if (is_on("TX") || is_on("VOIP_TX")) {
		snprintf(why, room, "not while the radio is transmitting");
		return -1;
	}
	if (strcmp(value, "HEAR") && !is_mode_spoken()) {
		snprintf(why, room, "a clip is for USB, LSB, AM, RADE1 and RADE2");
		return -1;
	}
	if (!strcmp(value, "REC") && atomic_load(&is_clip_being_saved)) {
		snprintf(why, room, "the last clip is still being saved");
		return -1;
	}
	if (strcmp(value, "REC") && !is_clip("REC") && atomic_load(&clip_count) == 0) {
		snprintf(why, room, "there is no clip yet: record one with REC");
		return -1;
	}
	stop_what_is_done();
	stop_listening();
	if (strcmp(value, "REC") && atomic_load(&clip_count) == 0) {
		snprintf(why, room, "there is no clip yet: record one with REC");
		control_update("CLIP", "IDLE");
		return -1;
	}
	if (!strcmp(value, "REC")) {
		atomic_store(&taken_count, 0);
		envelope_points_made = 0;
		memset(envelope, 0, sizeof(envelope));
		begin_job(TAKE_CLIP);
	}
	if (!strcmp(value, "HEAR"))
		begin_job(HEAR_CLIP);
	if (!strcmp(value, "SEND"))
		begin_job(SEND_CLIP);
	return 0;
}

static float strength_at(const int32_t *samples, int last) {
	float in_phase = 0;
	float quadrature = 0;
	int i;

	for (i = 0; i < ENVELOPE_TAPS && i <= last; i++) {
		in_phase += taps_in_phase[i] * (float)samples[last - i];
		quadrature += taps_in_quadrature[i] * (float)samples[last - i];
	}
	return sqrtf(in_phase * in_phase + quadrature * quadrature);
}

static uint8_t envelope_point(const int32_t *samples, int first) {
	float greatest = 0;
	float strength;
	int i;

	for (i = 0; i < ENVELOPE_SAMPLES_A_POINT; i += ENVELOPE_EVERY) {
		strength = strength_at(samples, first + i);
		if (strength > greatest)
			greatest = strength;
	}
	return (uint8_t)held_to(greatest * ENVELOPE_HIGHEST / ENVELOPE_FULL, ENVELOPE_HIGHEST);
}

// the envelope of the clip being taken, a point to half a millisecond, going
// round to the start when the points are full, as core_sdr.c's does. Only
// what has come since the last time is worked out, and never more than is
// shown
const uint8_t *recorder_clip_envelope(void) {
	const int32_t *samples = clip_buffers[!atomic_load(&clip_in_use)];
	int points = atomic_load(&taken_count) / ENVELOPE_SAMPLES_A_POINT;

	if (envelope_points_made < points - RECORDER_ENVELOPE_POINTS)
		envelope_points_made = points - RECORDER_ENVELOPE_POINTS;
	while (envelope_points_made < points) {
		envelope[envelope_points_made % RECORDER_ENVELOPE_POINTS]
			= envelope_point(samples, envelope_points_made * ENVELOPE_SAMPLES_A_POINT);
		envelope_points_made++;
	}
	return envelope;
}

// a file's name with the time and where the radio is
static void name_a_file(char *path, int room) {
	static time_t last;
	char stamp[32];
	time_t now = time(NULL);
	struct tm utc;

	// two begun in the one second are not to have the one name
	if (now <= last && last - now < SAME_NAME_WITHIN_S)
		now = last + 1;
	last = now;

	gmtime_r(&now, &utc);
	strftime(stamp, sizeof(stamp), "%Y%m%d_%H%M%S", &utc);
	snprintf(path, room, "%s/%s_%dkHz_%s.wav", folder, stamp,
		control_get_int("FREQ") / HZ_PER_KHZ, control_get("MODE"));
}

static int begin_file(void) {
	char path[PATH_ROOM + CONTROL_VALUE_MAX];

	name_a_file(path, sizeof(path));
	file_began_ms = poll_ms;
	return give_order(BEGIN_CONTACT, path, atomic_load(&contact_put), NULL, 0);
}

static int apply_record(struct control *c, const char *value, char *why, int room) {
	(void)c;
	if (!strcmp(value, "OFF")) {
		atomic_store(&is_recording, 0);
		give_order(END_CONTACT, "", atomic_load(&contact_put), NULL, 0);
		return 0;
	}
	mkdir(folder, FOLDER_MODE);
	atomic_store(&trouble, NO_TROUBLE);
	atomic_store(&samples_lost, 0);
	if (!begin_file()) {
		snprintf(why, room, "the drive is busy: try again");
		return -1;
	}
	atomic_store(&is_recording, 1);
	return 0;
}

static int apply_listen(struct control *c, const char *value, char *why, int room) {
	char path[PATH_ROOM + CONTROL_VALUE_MAX];

	(void)c;
	if (value[0] == 0) {
		end_job();
		give_order(END_LISTEN, "", 0, NULL, 0);
		return 0;
	}
	if (strchr(value, '/') != NULL || value[0] == '.') {
		snprintf(why, room, "the name of a recording");
		return -1;
	}
	if (is_on("TX") || is_on("VOIP_TX") || is_clip("REC") || is_clip("SEND")) {
		snprintf(why, room, "not while the radio is transmitting or taking a clip");
		return -1;
	}
	end_job();
	control_update("CLIP", "IDLE");
	snprintf(path, sizeof(path), "%s/%s", folder, value);
	atomic_store(&is_listen_ready, 0);
	if (!give_order(BEGIN_LISTEN, path, 0, NULL, 0)) {
		snprintf(why, room, "the drive is busy: try again");
		return -1;
	}
	begin_job(PLAY_FILE);
	return 0;
}

static int apply_clip_seconds(struct control *c, const char *value, char *why, int room) {
	(void)c;
	(void)value;
	snprintf(why, room, "the clip is recorded with CLIP REC");
	return -1;
}

static struct control record_control = {
	.group = "RECORDER", .name = "RECORD", .kind = CONTROL_CHOICE,
	.choices = "OFF/ON", .value = "OFF", .apply = apply_record,
};

static struct control clip_control = {
	.group = "RECORDER", .name = "CLIP", .kind = CONTROL_CHOICE,
	.choices = "IDLE/REC/HEAR/SEND", .value = "IDLE", .apply = apply_clip,
};

static struct control clip_seconds = {
	.group = "RECORDER", .name = "CLIP_SECONDS", .kind = CONTROL_NUMBER,
	.min = 0, .max = RECORDER_CLIP_MOST_S, .step = 1, .value = "0",
	.apply = apply_clip_seconds,
};

static struct control listen_control = {
	.group = "RECORDER", .name = "LISTEN", .kind = CONTROL_TEXT,
	.apply = apply_listen,
};

void recorder_on_say(void (*fn)(const char *text)) {
	say = fn;
}

int recorder_is_taking_clip(void) {
	return is_open && is_clip("REC");
}

int recorder_is_sending_clip(void) {
	return is_open && is_clip("SEND");
}

void recorder_stop_clip(void) {
	if (!is_open || is_clip("IDLE"))
		return;
	stop_what_is_done();
	control_update("CLIP", "IDLE");
}

long recorder_samples_lost(void) {
	return atomic_load(&samples_lost);
}

// the radio goes to transmit: nothing is heard or taken meanwhile. It goes
// back to receive: whatever stopped it, the clip is not to key it again
void recorder_tx_changed(int is_transmitting) {
	if (!is_open)
		return;
	if (is_transmitting)
		stop_listening();
	if (is_transmitting != recorder_is_sending_clip())
		recorder_stop_clip();
}

static void say_trouble(void) {
	enum trouble what = (enum trouble)atomic_exchange(&trouble, NO_TROUBLE);

	if (what == NO_TROUBLE)
		return;
	if (what == CLIP_NOT_SAVED) {
		tell("the clip could not be saved: it lasts until the radio is restarted");
		return;
	}
	if (what == CANNOT_READ) {
		tell("that recording cannot be read");
		return;
	}
	if (is_on("RECORD")) {
		atomic_store(&is_recording, 0);
		give_order(END_CONTACT, "", atomic_load(&contact_put), NULL, 0);
		control_update("RECORD", "OFF");
	}
	if (what == DRIVE_FULL)
		tell("recording stopped: less than 1 GB is free on the drive");
	else
		tell("recording stopped: the drive could not be written");
}

void recorder_poll(long now_ms) {
	unsigned here;

	poll_ms = now_ms;
	if (!is_open)
		return;
	say_trouble();
	if (is_job_done()) {
		recorder_stop_clip();
		stop_listening();
	}
	if ((recorder_is_taking_clip() || recorder_is_sending_clip()) && !is_mode_spoken())
		recorder_stop_clip();
	if (is_on("RECORD") && now_ms - file_began_ms >= FILE_LASTS_MS) {
		here = atomic_load(&contact_put);
		if (give_order(END_CONTACT, "", here, NULL, 0)) {
			char path[PATH_ROOM + CONTROL_VALUE_MAX];

			name_a_file(path, sizeof(path));
			give_order(BEGIN_CONTACT, path, here, NULL, 0);
			file_began_ms = now_ms;
		}
	}
}

static void load_clip(void) {
	struct wav_file wav;

	if (wav_open(&wav, clip_path) < 0)
		return;
	if (wav.rate_hz == RECORDER_RATE_HZ && wav.sample_bytes == CLIP_BYTES)
		atomic_store(&clip_count, wav_read(&wav, clip_buffers[0], CLIP_SAMPLES));
	wav_close(&wav);
	tell_clip_seconds();
}

void recorder_use_folder(const char *recordings) {
	snprintf(folder, sizeof(folder), "%s", recordings);
}

int recorder_open(const char *recordings, const char *clip_file) {
	static int is_registered;

	recorder_use_folder(recordings);
	snprintf(clip_path, sizeof(clip_path), "%s", clip_file);
	make_filters();
	make_envelope_filter();
	if (!is_registered && (control_register(&record_control) < 0 || control_register(&clip_control) < 0
			|| control_register(&clip_seconds) < 0 || control_register(&listen_control) < 0))
		return -1;
	is_registered = 1;
	load_clip();
	end_job();
	atomic_store(&is_quitting, 0);
	if (pthread_create(&worker, NULL, work, NULL) != 0)
		return -1;
	is_open = 1;
	return 0;
}

// what is being recorded is finished and its file closed
void recorder_close(void) {
	if (!is_open)
		return;
	recorder_stop_clip();
	stop_listening();
	if (is_on("RECORD")) {
		apply_record(&record_control, "OFF", NULL, 0);
		control_update("RECORD", "OFF");
	}
	is_open = 0;
	atomic_store(&is_quitting, 1);
	pthread_join(worker, NULL);
}
