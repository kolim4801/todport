/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef TOD_BINK_H
#define TOD_BINK_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "vfs/vfs.h"

enum { TOD_BINK_MAX_FRAMES = 65536, TOD_BINK_MAX_AUDIO = 8, TOD_BINK_MAX_DIM = 4096 };
typedef struct { uint16_t sample_rate; uint16_t flags; uint32_t track_id; } tod_bink_audio_track;
typedef struct {
    char fourcc[5];
    uint32_t file_size, frame_count, max_frame_size, width, height, fps_num, fps_den, video_flags, audio_track_count, duration_ms;
    tod_bink_audio_track audio[TOD_BINK_MAX_AUDIO];
    uint32_t *frame_offsets;
    uint8_t *keyframes;
} tod_bink_info;
bool tod_bink_parse(const uint8_t *buf, size_t len, tod_bink_info *out);
typedef struct tod_bink_audio_job tod_bink_audio_job;
tod_bink_audio_job *tod_bink_audio_start(const uint8_t *bik_buf, size_t bik_len);
/* Returns 0 while extracting, 1 when ready, or -1 on failure or timeout. */
int tod_bink_audio_step(tod_bink_audio_job *job);
/* Transfers ownership of the WAV buffer to the caller. */
bool tod_bink_audio_take_wav(tod_bink_audio_job *job, uint8_t **out_wav, size_t *out_len);
void tod_bink_audio_close(tod_bink_audio_job *job);
void tod_bink_free(tod_bink_info *info);
bool tod_bink_frame_slice(const tod_bink_info *info, const uint8_t *buf, size_t len, uint32_t idx, const uint8_t **out_ptr, size_t *out_len, bool *out_keyframe);
size_t tod_bink_list_vfs(const tod_vfs *vfs, char paths[][96], size_t max_paths);
typedef struct tod_bink_player tod_bink_player;
tod_bink_player *tod_bink_player_open(const uint8_t *bik_buf, size_t bik_len);
bool tod_bink_player_has_audio(const tod_bink_player *p);
bool tod_bink_player_next_rgba(tod_bink_player *p, uint8_t *out_rgba, size_t rgba_cap, uint32_t *out_w, uint32_t *out_h);
void tod_bink_player_info(const tod_bink_player *p, uint32_t *w, uint32_t *h, uint32_t *frames, uint32_t *fps_num, uint32_t *fps_den, bool *has_decoder);
void tod_bink_player_close(tod_bink_player *p);
#endif
