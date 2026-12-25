/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef TOD_BINK_AUDIO_H
#define TOD_BINK_AUDIO_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct tod_bink_audio_dec tod_bink_audio_dec;

typedef struct {
    size_t bit_pos;
    size_t produced_bytes;
    uint32_t expected_bytes;
    bool started;
} tod_bink_audio_cursor;

/* Decodes up to max_blocks transforms, resuming from cursor. Returns 0
 * if more remain, 1 when finished, and -1 on error. Output counts are per call. */
int tod_bink_audio_dec_packet_step(tod_bink_audio_dec *dec,
                                   const uint8_t *pkt, size_t pkt_len,
                                   tod_bink_audio_cursor *cursor, size_t max_blocks,
                                   int16_t *out_pcm, size_t out_cap_samples,
                                   size_t *out_samples, size_t *out_blocks_done);

/* revision is fourcc[3]. Flags 0x2000 and 0x1000 identify stereo and DCT.
 * Returns NULL for unsupported or invalid parameters. */
tod_bink_audio_dec *tod_bink_audio_dec_create(char revision, uint16_t sample_rate,
                                             uint16_t flags);
void tod_bink_audio_dec_destroy(tod_bink_audio_dec *dec);

/* pkt starts with the little-endian uncompressed byte count, after the
 * container's packet length. Capacity and output count are in int16_t samples.
 * Output is interleaved PCM. On failure the count is zero and output may have
 * been partially written. The overlap state advances only on success. */
bool tod_bink_audio_dec_packet(tod_bink_audio_dec *dec,
                               const uint8_t *pkt, size_t pkt_len,
                               int16_t *out_pcm, size_t out_cap_samples,
                               size_t *out_samples);
uint8_t tod_bink_audio_dec_channels(const tod_bink_audio_dec *dec);
uint16_t tod_bink_audio_dec_rate(const tod_bink_audio_dec *dec);
#endif
