/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef TOD_BINK_VIDEO_H
#define TOD_BINK_VIDEO_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct tod_bink_video_dec tod_bink_video_dec;

/* revision is fourcc[3]; dimensions must be in the range 1..4096. */
tod_bink_video_dec *tod_bink_video_dec_create(char revision, uint32_t width,
                                              uint32_t height, uint32_t video_flags);
void tod_bink_video_dec_destroy(tod_bink_video_dec *dec);

/* Decode the video slice following all audio packets into width*height RGBA pixels. */
bool tod_bink_video_dec_frame(tod_bink_video_dec *dec,
                              const uint8_t *video_data, size_t video_len,
                              uint8_t *out_rgba, size_t rgba_cap);
#endif
