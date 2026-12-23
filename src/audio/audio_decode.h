/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef TOD_AUDIO_DECODE_H
#define TOD_AUDIO_DECODE_H

#include <stddef.h>
#include <stdint.h>

enum {
  TOD_AUDIO_RATE = 44100,
  TOD_AUDIO_MAX_FRAMES = 44100u * 600u
};

typedef struct tod_audio_clip {
  int16_t *samples; /* 44100 Hz stereo, interleaved signed 16-bit samples. */
  uint32_t frame_count;
  uint32_t orig_rate;
  uint32_t orig_ch;
} tod_audio_clip;

/* Success transfers sample ownership to the caller. Errors leave out untouched. */
int tod_audio_decode_wav(const uint8_t *data, size_t len, tod_audio_clip *out);
int tod_audio_decode_mp3(const uint8_t *data, size_t len, tod_audio_clip *out);
int tod_audio_decode_auto(const uint8_t *data, size_t len, tod_audio_clip *out);
void tod_audio_clip_free(tod_audio_clip *clip);

#endif
