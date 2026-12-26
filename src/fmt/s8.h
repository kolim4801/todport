/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef TOD_S8_H
#define TOD_S8_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "vfs/vfs.h"

#define TOD_S8_HEADER_BYTES 40u
#define TOD_S8_FRAME_HEADER_BYTES 17u
#define TOD_S8_PALETTE_ENTRIES 256u
#define TOD_S8_PALETTE_BYTES 512u
#define TOD_S8_MAX_FILE_BYTES (16u * 1024u * 1024u)
#define TOD_S8_MAX_FRAMES 16384u
#define TOD_S8_MAX_PALETTES 16u
#define TOD_S8_MAX_DIM 2048u
#define TOD_S8_MAX_CANVAS_PIXELS (2048u * 2048u)
#define TOD_S8_FLAG_ALPHA_OP 0x0001u

typedef enum tod_s8_status {
    TOD_S8_OK = 0,
    TOD_S8_ERR_ARG,
    TOD_S8_ERR_FORMAT,
    TOD_S8_ERR_UNSUPPORTED_MODE,
    TOD_S8_ERR_NO_PALETTE,
    TOD_S8_ERR_LIMIT,
    TOD_S8_ERR_NOMEM,
    TOD_S8_ERR_VFS
} tod_s8_status;

typedef enum tod_s8_mode {
    TOD_S8_MODE_RLE_ALPHA = 0,
    TOD_S8_MODE_RLE_REPEAT = 1,
    TOD_S8_MODE_ALPHA_SPANS = 4
} tod_s8_mode;

typedef struct tod_s8_rect {
    uint16_t top;
    uint16_t bottom;
    uint16_t left;
    uint16_t right;
} tod_s8_rect;

typedef struct tod_s8_palette {
    uint16_t rgb565[TOD_S8_PALETTE_ENTRIES];
} tod_s8_palette;

typedef struct tod_s8_frame_info {
    uint16_t canvas_width;
    uint16_t canvas_height;
    tod_s8_rect rect;
    uint16_t palette_index;
    tod_s8_mode mode;
} tod_s8_frame_info;

typedef struct tod_s8_image {
    uint32_t width;
    uint32_t height;
    uint16_t canvas_width;
    uint16_t canvas_height;
    /* Placement within canvas: rect.left/top when cropped, 0 when full_canvas. */
    uint16_t offset_x;
    uint16_t offset_y;
    uint8_t *rgba;
    size_t rgba_size;
    uint16_t *row_min_x;
    uint16_t *row_max_x;
} tod_s8_image;

typedef struct tod_s8 tod_s8;

const char *tod_s8_status_str(tod_s8_status status);
void tod_s8_rgb565_to_rgba(uint16_t rgb565, uint8_t alpha, uint8_t out_rgba[4]);
uint8_t tod_s8_transparency_to_alpha(uint8_t transparency);

bool tod_s8_probe_header(const uint8_t *data, size_t len);
tod_s8_status tod_s8_open(const uint8_t *data, size_t len, tod_s8 **out_s8);
tod_s8_status tod_s8_load_vfs(const tod_vfs *vfs, const char *path, tod_s8 **out_s8);
void tod_s8_free(tod_s8 *s8);

uint16_t tod_s8_frame_count(const tod_s8 *s8);
uint16_t tod_s8_palette_count(const tod_s8 *s8);
uint16_t tod_s8_flags(const tod_s8 *s8);
tod_s8_rect tod_s8_bbox(const tod_s8 *s8);
bool tod_s8_palette_get(const tod_s8 *s8, uint16_t palette_index, tod_s8_palette *out_pal);
bool tod_s8_frame_info_get(const tod_s8 *s8, uint16_t frame_index,
                           tod_s8_frame_info *out_info);

tod_s8_status tod_s8_validate_frame(const tod_s8 *s8, uint16_t frame_index);
tod_s8_status tod_s8_validate_all(const tod_s8 *s8);
/* Release *out_img with tod_s8_image_free() before reuse; left unmodified on error.
 * Set full_canvas to decode into the full canvas instead of the frame rectangle. */
tod_s8_status tod_s8_decode_frame(const tod_s8 *s8, uint16_t frame_index,
                                  const tod_s8_palette *palette_override, bool full_canvas,
                                  tod_s8_image *out_img);
void tod_s8_image_free(tod_s8_image *img);

#endif
