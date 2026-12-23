/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "audio/audio.h"

#include <stdio.h>
#include <string.h>

#define CHECK(c) do { if (!(c)) { \
  fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); return 1; \
} } while (0)

static void put16(uint8_t *p, uint16_t n)
{
  p[0] = (uint8_t)n; p[1] = (uint8_t)(n >> 8);
}

static void put32(uint8_t *p, uint32_t n)
{
  put16(p, (uint16_t)n); put16(p + 2, (uint16_t)(n >> 16));
}

static size_t wav(uint8_t *buf, uint32_t rate, uint16_t ch, uint16_t bits,
                  const uint8_t *pcm, uint32_t len)
{
  uint16_t align = (uint16_t)(ch * bits / 8);
  memset(buf, 0, 44 + len + (len & 1));
  memcpy(buf, "RIFF", 4); put32(buf + 4, 36 + len + (len & 1));
  memcpy(buf + 8, "WAVEfmt ", 8); put32(buf + 16, 16);
  put16(buf + 20, 1); put16(buf + 22, ch); put32(buf + 24, rate);
  put32(buf + 28, rate * align); put16(buf + 32, align); put16(buf + 34, bits);
  memcpy(buf + 36, "data", 4); put32(buf + 40, len);
  memcpy(buf + 44, pcm, len);
  return 44 + len + (len & 1);
}

static int test_decode(void)
{
  uint8_t buf[64];
  const uint8_t pcm8[] = {0, 128, 255};
  const uint8_t mono16[] = {0x00, 0x80, 0xff, 0x7f};
  const uint8_t stereo16[] = {0x00, 0x80, 0xff, 0x7f, 0x34, 0x12, 0xcc, 0xed};
  tod_audio_clip clip = {0};
  size_t len = wav(buf, 22050, 1, 8, pcm8, sizeof pcm8);
  CHECK(tod_audio_decode_wav(buf, len, &clip) == 0);
  CHECK(clip.orig_rate == 22050 && clip.orig_ch == 1 && clip.frame_count == 6);
  CHECK(clip.samples[0] == -32768 && clip.samples[1] == -32768);
  CHECK(clip.samples[2] == -16384 && clip.samples[3] == -16384);
  CHECK(clip.samples[4] == 0 && clip.samples[8] == 32512 && clip.samples[11] == 32512);
  tod_audio_clip_free(&clip);

  len = wav(buf, 22254, 1, 16, mono16, sizeof mono16);
  CHECK(tod_audio_decode_wav(buf, len, &clip) == 0);
  CHECK(clip.orig_rate == 22254 && clip.orig_ch == 1 && clip.frame_count == 4);
  CHECK(clip.samples[0] == -32768 && clip.samples[1] == -32768);
  CHECK(clip.samples[2] == 302 && clip.samples[3] == 302);
  CHECK(clip.samples[4] == 32767 && clip.samples[7] == 32767);
  tod_audio_clip_free(&clip);

  len = wav(buf, 44100, 2, 16, stereo16, sizeof stereo16);
  CHECK(tod_audio_decode_wav(buf, len, &clip) == 0);
  CHECK(clip.orig_rate == 44100 && clip.orig_ch == 2 && clip.frame_count == 2);
  CHECK(clip.samples[0] == -32768 && clip.samples[1] == 32767);
  CHECK(clip.samples[2] == 4660 && clip.samples[3] == -4660);
  tod_audio_clip_free(&clip);

  tod_audio_clip sentinel = {NULL, 17, 18, 19};
  clip = sentinel;
  CHECK(tod_audio_decode_wav(buf, len - 1, &clip) != 0);
  CHECK(clip.samples == sentinel.samples && clip.frame_count == 17 && clip.orig_rate == 18 && clip.orig_ch == 19);
  put16(buf + 32, 0);
  CHECK(tod_audio_decode_wav(buf, len, &clip) != 0);
  CHECK(clip.frame_count == 17 && clip.orig_rate == 18 && clip.orig_ch == 19);
  const uint8_t bad_mp3[] = {0xff, 0xfb, 0x90, 0x64, 0, 0, 0, 0};
  CHECK(tod_audio_decode_mp3(bad_mp3, sizeof bad_mp3, &clip) != 0);
  CHECK(clip.samples == NULL && clip.frame_count == 17 && clip.orig_rate == 18 && clip.orig_ch == 19);
  return 0;
}

static int test_malformed_mp3_side_info(void)
{
  /* One complete MPEG-1 Layer III stereo frame at 128 kb/s and 44.1 kHz. */
  uint8_t frame[417] = {0xff, 0xfb, 0x90, 0x64};
  tod_audio_clip clip = {NULL, 17, 18, 19};

  memset(frame + 4, 0xff, 32);
  CHECK(tod_audio_decode_mp3(frame, sizeof frame, &clip) != 0);

  /* One big_values pair with zero or one bit for a code and its signs. */
  memset(frame + 4, 0, 32);
  frame[9] = 0x80; /* big_values = 1 */
  for (unsigned part_23_length = 0; part_23_length <= 1; part_23_length++) {
    frame[7] = (uint8_t)part_23_length;
    for (unsigned table = 1; table <= 16; table += 15) {
      frame[10] = (uint8_t)(table >> 3);
      frame[11] = (uint8_t)(table << 5);
      CHECK(tod_audio_decode_mp3(frame, sizeof frame, &clip) != 0);
      CHECK(clip.samples == NULL && clip.frame_count == 17 &&
            clip.orig_rate == 18 && clip.orig_ch == 19);
    }
  }
  return 0;
}

static int test_truncated_mp3_frame(void)
{
  /* The header advertises a 417-byte frame, but the main data is truncated. */
  const uint8_t frame[40] = {0xff, 0xfb, 0x90, 0x64};
  tod_audio_clip clip = {NULL, 17, 18, 19};
  CHECK(tod_audio_decode_mp3(frame, sizeof frame, &clip) != 0);
  CHECK(clip.samples == NULL && clip.frame_count == 17 &&
        clip.orig_rate == 18 && clip.orig_ch == 19);
  return 0;
}

static int test_mixer(void)
{
  int16_t samples[] = {20000, -20000, 10000, -10000};
  tod_audio_clip clip = {samples, 2, 44100, 2};
  tod_audio_mixer m;
  int16_t out[8];
  tod_audio_mixer_init(&m);
  tod_audio_mixer_set_volumes(&m, 120, -5, 120, false);
  CHECK(m.master == 100 && m.music == 0 && m.sfx == 100);
  CHECK(tod_audio_mixer_play_clip(&m, &clip, 255, -127, false) == 0);
  tod_audio_mixer_mix(&m, out, 1);
  CHECK(out[0] == 20000 && out[1] == 0);
  tod_audio_mixer_stop_clip(&m, &clip);
  CHECK(tod_audio_mixer_play_clip(&m, &clip, 50, 127, true) == 0);
  tod_audio_mixer_mix(&m, out, 1);
  CHECK(out[0] == 0 && out[1] == -10000);
  tod_audio_mixer_set_volumes(&m, 100, 100, 100, true);
  tod_audio_mixer_mix(&m, out, 1);
  CHECK(out[0] == 0 && out[1] == 0);
  tod_audio_mixer_stop_clip(&m, &clip);
  tod_audio_mixer_set_volumes(&m, 100, 100, 100, false);
  CHECK(tod_audio_mixer_play_clip(&m, &clip, 100, 0, true) == 0);
  CHECK(tod_audio_mixer_play_clip(&m, &clip, 100, 0, true) == 0);
  tod_audio_mixer_mix(&m, out, 1);
  CHECK(out[0] == INT16_MAX && out[1] == INT16_MIN);
  tod_audio_mixer_stop_clip(&m, &clip);
  tod_audio_mixer_mix(&m, out, 1);
  CHECK(out[0] == 0 && out[1] == 0);
  tod_audio_mixer_set_music(&m, &clip);
  tod_audio_mixer_mix(&m, out, 4);
  CHECK(out[0] == 0 && out[1] == 0);
  CHECK(out[2] > 0 && out[3] < 0 && out[4] > out[2]);
  CHECK(m.music_pos == 0 && m.music_fade == 4);
  m.music_fade = TOD_AUDIO_RATE / 20;
  tod_audio_mixer_mix(&m, out, 3);
  CHECK(out[0] == 20000 && out[2] == 10000 && out[4] == 20000);
  tod_audio_mixer_set_music(&m, NULL);
  CHECK(m.music_clip == NULL);
  int16_t constant[] = {10000, 10000};
  tod_audio_clip constant_clip = {constant, 1, 44100, 2};
  CHECK(tod_audio_mixer_play_clip(&m, &constant_clip, 100, 0, false) == 0);
  tod_audio_mixer_mix(&m, out, 1);
  CHECK(out[0] >= 9900 && out[0] <= 10100 && out[1] >= 9900 && out[1] <= 10100);
  CHECK(tod_audio_mixer_play_clip(&m, &constant_clip, 100, -100, false) == 0);
  tod_audio_mixer_mix(&m, out, 1);
  CHECK(out[0] >= 9900 && out[0] <= 10100 && out[1] == 0);
  CHECK(tod_audio_mixer_play_clip(&m, &constant_clip, 100, 100, false) == 0);
  tod_audio_mixer_mix(&m, out, 1);
  CHECK(out[0] == 0 && out[1] >= 9900 && out[1] <= 10100);
  tod_audio_mixer_set_music(&m, &constant_clip);
  m.music_fade = TOD_AUDIO_RATE / 20;
  tod_audio_mixer_mix(&m, out, 1);
  CHECK(out[0] >= 9900 && out[0] <= 10100 && out[1] >= 9900 && out[1] <= 10100);
  return 0;
}

int main(void)
{
  tod_audio_system sys;
  CHECK(test_decode() == 0);
  CHECK(test_malformed_mp3_side_info() == 0);
  CHECK(test_truncated_mp3_frame() == 0);
  CHECK(test_mixer() == 0);
  CHECK(tod_audio_init(&sys, NULL, false) == 0);
  CHECK(sys.dev == 0 && sys.vfs == NULL);
  tod_audio_shutdown(&sys);
  return 0;
}
