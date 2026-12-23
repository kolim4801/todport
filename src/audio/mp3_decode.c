/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "audio/mp3_decode.h"
#include "audio/audio_decode.h"

#include <limits.h>
#include <stdlib.h>
#include <string.h>

#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wpedantic"
#pragma GCC diagnostic ignored "-Wunused-function"
#pragma GCC diagnostic ignored "-Wsign-compare"
#pragma GCC diagnostic ignored "-Wconversion"
#pragma GCC diagnostic ignored "-Wshadow"
#if !defined(__clang__)
#pragma GCC diagnostic ignored "-Wmaybe-uninitialized"
#endif
#endif
#define MINIMP3_ONLY_MP3
#define MINIMP3_IMPLEMENTATION
#include "minimp3.h"
#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic pop
#endif

int tod_mp3_decode_pcm16(const uint8_t *data, size_t len, int16_t **out_pcm,
                         uint32_t *out_frames, uint32_t *out_rate, uint32_t *out_ch)
{
  if (!data || !out_pcm || !out_frames || !out_rate || !out_ch ||
      len < 4 || len > INT_MAX / 2)
    return -1;

  /* ID3v2 stores its payload length in four 7-bit bytes. */
  if (memcmp(data, "ID3", 3) == 0) {
    if (len < 10 || data[3] < 2 || data[3] > 4 ||
        ((data[6] | data[7] | data[8] | data[9]) & 0x80))
      return -1;
    size_t tag = ((size_t)data[6] << 21) | ((size_t)data[7] << 14) |
                 ((size_t)data[8] << 7) | data[9];
    tag += 10;
    if (data[3] == 4 && (data[5] & 0x10))
      tag += 10;
    if (tag > len)
      return -1;
    data += tag;
    len -= tag;
  }
  if (len >= 128 && memcmp(data + len - 128, "TAG", 3) == 0)
    len -= 128;

  mp3dec_t decoder;
  mp3dec_init(&decoder);
  int16_t *pcm = NULL;
  uint32_t frames = 0, rate = 0, ch = 0, capacity = 0;
  while (len) {
    mp3dec_frame_info_t info = {0};
    int16_t samples[MINIMP3_MAX_SAMPLES_PER_FRAME];
    int count = mp3dec_decode_frame(&decoder, data, (int)len, samples, &info);
    if (info.frame_bytes <= 0 || (size_t)info.frame_bytes > len ||
        info.frame_offset || info.layer != 3 || info.hz < 4000 || info.hz > 96000 ||
        (info.channels != 1 && info.channels != 2) ||
        (rate && (rate != (uint32_t)info.hz || ch != (uint32_t)info.channels)) ||
        count < 0 || (uint64_t)frames + (uint32_t)count > (uint64_t)info.hz * 600u)
      goto fail;

    rate = (uint32_t)info.hz;
    ch = (uint32_t)info.channels;
    data += info.frame_bytes;
    len -= (size_t)info.frame_bytes;
    /* A stream may start before its bit reservoir has filled. minimp3
     * invalidates its saved header when it encounters malformed side info. */
    if (!count) {
      if (frames || decoder.header[0] != 0xff)
        goto fail;
      continue;
    }

    uint32_t needed = frames + (uint32_t)count;
    if (capacity < needed) {
      uint32_t next = capacity ? capacity + capacity / 2 : 4096;
      if (next < needed)
        next = needed;
      if (next > (uint64_t)rate * 600u)
        next = rate * 600u;
      if (next > SIZE_MAX / (ch * sizeof(*pcm)))
        goto fail;
      int16_t *grown = realloc(pcm, (size_t)next * ch * sizeof(*pcm));
      if (!grown)
        goto fail;
      pcm = grown;
      capacity = next;
    }
    memcpy(pcm + (size_t)frames * ch, samples, (size_t)count * ch * sizeof(*pcm));
    frames = needed;
  }

  if (!frames)
    goto fail;
  *out_pcm = pcm;
  *out_frames = frames;
  *out_rate = rate;
  *out_ch = ch;
  return 0;

fail:
  free(pcm);
  return -1;
}
