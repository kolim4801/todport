/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef TOD_MP3_DECODE_H
#define TOD_MP3_DECODE_H

#include <stddef.h>
#include <stdint.h>

/* The caller frees the returned interleaved PCM. Errors leave outputs untouched. */
int tod_mp3_decode_pcm16(const uint8_t *data, size_t len, int16_t **out_pcm,
                         uint32_t *out_frames, uint32_t *out_rate, uint32_t *out_ch);

#endif
