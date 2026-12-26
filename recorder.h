// SPDX-License-Identifier: GPL-3.0-or-later
//
// recorder.h — a contact recorded, and a voice clip recorded, heard and
// transmitted. See recorder.c.

#pragma once

#include <stdint.h>

#define RECORDER_RATE_HZ 16000
#define RECORDER_FOLDER "data/recordings"
#define RECORDER_CLIP_FILE "data/voice_clip.wav"
#define RECORDER_CLIP_MOST_S 60
#define RECORDER_ENVELOPE_POINTS 400

// the thread's that owns the controls
int recorder_open(const char *folder, const char *clip_file);
void recorder_use_folder(const char *folder);
void recorder_close(void);
void recorder_on_say(void (*say)(const char *text));
void recorder_poll(long now_ms);
void recorder_tx_changed(int is_transmitting);
int recorder_is_taking_clip(void);
const uint8_t *recorder_clip_envelope(void);
int recorder_is_sending_clip(void);
void recorder_stop_clip(void);
long recorder_samples_lost(void);

// the audio thread's
void recorder_microphone(int32_t *microphone, int frames, int is_transmitting);
void recorder_heard(const int32_t *samples, int frames, int is_speech);
void recorder_speaker(int32_t *speaker, int frames);
