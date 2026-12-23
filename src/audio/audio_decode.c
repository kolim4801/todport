/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "audio/audio_decode.h"
#include "audio/mp3_decode.h"

#include <stdlib.h>
#include <string.h>

static uint16_t read_u16(const uint8_t *p)
{
  return (uint16_t)(p[0] | (uint16_t)p[1] << 8);
}

static uint32_t read_u32(const uint8_t *p)
{
  return read_u16(p) | (uint32_t)read_u16(p + 2) << 16;
}

static int16_t read_s16(const uint8_t *p)
{
  int32_t value = read_u16(p);
  return (int16_t)(value < 32768 ? value : value - 65536);
}

static uint32_t resampled_frames(uint64_t frames, uint32_t rate)
{
  if (!frames || frames > (uint64_t)TOD_AUDIO_MAX_FRAMES * rate / TOD_AUDIO_RATE)
    return 0;
  return (uint32_t)((frames * TOD_AUDIO_RATE + rate - 1) / rate);
}

/* Takes ownership of pcm on both success and failure. */
static int finish_clip(int16_t *pcm, uint32_t frames, uint32_t rate, uint32_t ch,
                       tod_audio_clip *out)
{
  uint32_t count = resampled_frames(frames, rate);
  if (!count) {
    free(pcm);
    return -1;
  }
  if (rate == TOD_AUDIO_RATE && ch == 2) {
    *out = (tod_audio_clip){pcm, frames, rate, ch};
    return 0;
  }
  int16_t *stereo = malloc((size_t)count * 2 * sizeof(*stereo));
  if (!stereo) {
    free(pcm);
    return -1;
  }

  uint32_t src = 0, phase = 0;
  for (uint32_t i = 0; i < count; ++i) {
    uint32_t next = src + (src + 1 < frames);
    for (uint32_t channel = 0; channel < 2; ++channel) {
      uint32_t input_ch = ch == 1 ? 0 : channel;
      int32_t a = pcm[(size_t)src * ch + input_ch];
      int32_t b = pcm[(size_t)next * ch + input_ch];
      stereo[2u * i + channel] = (int16_t)((a * (TOD_AUDIO_RATE - (int32_t)phase) +
                                           b * (int32_t)phase) / TOD_AUDIO_RATE);
    }
    phase += rate;
    src += phase / TOD_AUDIO_RATE;
    phase %= TOD_AUDIO_RATE;
  }

  free(pcm);
  *out = (tod_audio_clip){stereo, count, rate, ch};
  return 0;
}

static int decode_pcm(const uint8_t *data, size_t len, const uint8_t *fmt,
                      uint32_t rate, uint32_t ch, tod_audio_clip *out)
{
  uint32_t bits = read_u16(fmt + 14);
  uint32_t align = read_u16(fmt + 12);
  if ((bits != 8 && bits != 16) || align != ch * (bits / 8) ||
      len % align || !resampled_frames(len / align, rate))
    return -1;

  uint32_t frames = (uint32_t)(len / align);
  size_t count = (size_t)frames * ch;
  int16_t *pcm = malloc(count * sizeof(*pcm));
  if (!pcm)
    return -1;
  for (size_t i = 0; i < count; ++i)
    pcm[i] = bits == 8 ? (int16_t)(((int)data[i] - 128) * 256)
                       : read_s16(data + 2 * i);
  return finish_clip(pcm, frames, rate, ch, out);
}

typedef struct ima_state {
  int sample;
  int index;
} ima_state;

static int16_t ima_nibble(ima_state *state, unsigned code)
{
  static const int step_table[] = {
    7, 8, 9, 10, 11, 12, 13, 14, 16, 17, 19, 21, 23, 25, 28, 31,
    34, 37, 41, 45, 50, 55, 60, 66, 73, 80, 88, 97, 107, 118, 130, 143,
    157, 173, 190, 209, 230, 253, 279, 307, 337, 371, 408, 449, 494, 544,
    598, 658, 724, 796, 876, 963, 1060, 1166, 1282, 1411, 1552, 1707,
    1878, 2066, 2272, 2499, 2749, 3024, 3327, 3660, 4026, 4428, 4871,
    5358, 5894, 6484, 7132, 7845, 8630, 9493, 10442, 11487, 12635,
    13899, 15289, 16818, 18500, 20350, 22385, 24623, 27086, 29794, 32767
  };
  static const int index_delta[] = {-1, -1, -1, -1, 2, 4, 6, 8};
  int step = step_table[state->index];
  int delta = step >> 3;
  if (code & 1)
    delta += step >> 2;
  if (code & 2)
    delta += step >> 1;
  if (code & 4)
    delta += step;

  state->sample += (code & 8) ? -delta : delta;
  if (state->sample < INT16_MIN)
    state->sample = INT16_MIN;
  if (state->sample > INT16_MAX)
    state->sample = INT16_MAX;
  state->index += index_delta[code & 7];
  if (state->index < 0)
    state->index = 0;
  if (state->index > 88)
    state->index = 88;
  return (int16_t)state->sample;
}

static int decode_ima(const uint8_t *data, size_t len, const uint8_t *fmt,
                      size_t fmt_len, const uint8_t *fact, size_t fact_len,
                      uint32_t rate, uint32_t ch, tod_audio_clip *out)
{
  uint32_t align = read_u16(fmt + 12);
  uint32_t header = 4 * ch;
  uint32_t group = ch == 1 ? 1 : 8;
  if (read_u16(fmt + 14) != 4 || align < header || (align - header) % group ||
      fmt_len < 20 || read_u16(fmt + 16) < 2 || read_u16(fmt + 16) > fmt_len - 18)
    return -1;
  uint32_t per_block = 1 + (align - header) * 2 / ch;
  if (read_u16(fmt + 18) != per_block)
    return -1;

  uint32_t tail = (uint32_t)(len % align);
  if (tail && (tail < header || (tail - header) % group))
    return -1;
  uint64_t frames = (uint64_t)(len / align) * per_block;
  if (tail)
    frames += 1 + (tail - header) * 2 / ch;
  if (fact && (fact_len < 4 || !read_u32(fact) || read_u32(fact) > frames))
    return -1;
  if (!resampled_frames(frames, rate))
    return -1;

  int16_t *pcm = malloc((size_t)frames * ch * sizeof(*pcm));
  if (!pcm)
    return -1;
  int16_t *dst = pcm;
  for (size_t offset = 0; offset < len;) {
    size_t block = len - offset < align ? len - offset : align;
    const uint8_t *src = data + offset;
    ima_state state[2];
    for (uint32_t c = 0; c < ch; ++c) {
      state[c] = (ima_state){read_s16(src + 4 * c), src[4 * c + 2]};
      if (state[c].index > 88) {
        free(pcm);
        return -1;
      }
      *dst++ = (int16_t)state[c].sample;
    }

    /* Stereo stores four bytes (eight samples) for each channel in turn. */
    uint32_t bytes_per_ch = group / ch;
    for (size_t j = header; j < block; j += group) {
      for (uint32_t c = 0; c < ch; ++c) {
        for (uint32_t k = 0; k < bytes_per_ch; ++k) {
          unsigned codes = src[j + c * bytes_per_ch + k];
          dst[2 * k * ch + c] = ima_nibble(&state[c], codes & 15);
          dst[(2 * k + 1) * ch + c] = ima_nibble(&state[c], codes >> 4);
        }
      }
      dst += 2 * group;
    }
    offset += block;
  }
  return finish_clip(pcm, fact ? read_u32(fact) : (uint32_t)frames, rate, ch, out);
}

static int is_wave(const uint8_t *data, size_t len)
{
  return data && len >= 12 && memcmp(data, "RIFF", 4) == 0 &&
         memcmp(data + 8, "WAVE", 4) == 0;
}

int tod_audio_decode_wav(const uint8_t *data, size_t len, tod_audio_clip *out)
{
  if (!out || !is_wave(data, len))
    return -1;
  uint32_t riff_len = read_u32(data + 4);
  if (riff_len < 4 || riff_len > len - 8)
    return -1;
  size_t end = (size_t)riff_len + 8;

  const uint8_t *fmt = NULL, *payload = NULL, *fact = NULL;
  size_t fmt_len = 0, payload_len = 0, fact_len = 0;
  for (size_t offset = 12; offset < end;) {
    if (end - offset < 8)
      return -1;
    const uint8_t *chunk = data + offset;
    uint32_t size = read_u32(chunk + 4);
    offset += 8;
    if (size > end - offset || (size == end - offset && (size & 1)))
      return -1;
    if (!fmt && memcmp(chunk, "fmt ", 4) == 0) {
      fmt = data + offset;
      fmt_len = size;
    } else if (!payload && memcmp(chunk, "data", 4) == 0) {
      payload = data + offset;
      payload_len = size;
    } else if (!fact && memcmp(chunk, "fact", 4) == 0) {
      fact = data + offset;
      fact_len = size;
    }
    offset += (size_t)size + (size & 1);
  }
  if (fmt_len < 16 || !payload_len)
    return -1;

  uint16_t tag = read_u16(fmt);
  if (tag == 0x0055)
    return tod_audio_decode_mp3(payload, payload_len, out);

  uint32_t ch = read_u16(fmt + 2);
  uint32_t rate = read_u32(fmt + 4);
  if ((ch != 1 && ch != 2) || rate < 4000 || rate > 96000)
    return -1;
  if (tag == 0x0001)
    return decode_pcm(payload, payload_len, fmt, rate, ch, out);
  if (tag == 0x0011)
    return decode_ima(payload, payload_len, fmt, fmt_len, fact, fact_len, rate, ch, out);
  return -1;
}

int tod_audio_decode_mp3(const uint8_t *data, size_t len, tod_audio_clip *out)
{
  int16_t *pcm;
  uint32_t frames, rate, ch;
  if (!out || tod_mp3_decode_pcm16(data, len, &pcm, &frames, &rate, &ch) != 0)
    return -1;
  return finish_clip(pcm, frames, rate, ch, out);
}

int tod_audio_decode_auto(const uint8_t *data, size_t len, tod_audio_clip *out)
{
  return is_wave(data, len) ? tod_audio_decode_wav(data, len, out)
                            : tod_audio_decode_mp3(data, len, out);
}

void tod_audio_clip_free(tod_audio_clip *clip)
{
  if (clip) {
    free(clip->samples);
    *clip = (tod_audio_clip){0};
  }
}
