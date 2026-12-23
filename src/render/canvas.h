/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef TOD_CANVAS_H
#define TOD_CANVAS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "fmt/s8.h"
#include "vfs/vfs.h"

typedef struct {
  uint8_t *rgba;
  int32_t w, h;
  size_t stride;
} tod_canvas;

int tod_canvas_init(tod_canvas *c, int32_t w, int32_t h);
void tod_canvas_free(tod_canvas *c);
void tod_canvas_clear(tod_canvas *c, uint8_t r, uint8_t g, uint8_t b, uint8_t a);
void tod_canvas_fill_rect(tod_canvas *c, int32_t x, int32_t y, int32_t w,
                          int32_t h, uint8_t r, uint8_t g, uint8_t b, uint8_t a);
void tod_canvas_frame_rect(tod_canvas *c, int32_t x, int32_t y, int32_t w,
                           int32_t h, uint8_t r, uint8_t g, uint8_t b, uint8_t a);
void tod_canvas_blit_rgba(tod_canvas *c, int32_t dst_x, int32_t dst_y,
                          const uint8_t *src_rgba, int32_t src_w, int32_t src_h,
                          size_t src_stride, bool additive,
                          uint8_t tint_r, uint8_t tint_g, uint8_t tint_b);
void tod_canvas_blit_rgba_alpha(tod_canvas *c, int32_t dst_x, int32_t dst_y,
                                const uint8_t *src_rgba, int32_t src_w, int32_t src_h,
                                size_t src_stride, uint8_t alpha_scale,
                                uint8_t tint_r, uint8_t tint_g, uint8_t tint_b);
void tod_canvas_blit_s8(tod_canvas *c, int32_t canvas_x, int32_t canvas_y,
                        const tod_s8_image *img, bool additive,
                        uint8_t tint_r, uint8_t tint_g, uint8_t tint_b);
void tod_canvas_blit_s8_alpha(tod_canvas *c, int32_t canvas_x, int32_t canvas_y,
                              const tod_s8_image *img, uint8_t alpha_scale,
                              uint8_t tint_r, uint8_t tint_g, uint8_t tint_b);
void tod_canvas_blit_shadow(tod_canvas *c, int32_t foot_x, int32_t foot_y,
                            const tod_s8_image *img, int32_t sprite_x, int32_t sprite_y);

typedef struct {
  uint8_t glyph_w, glyph_h;
  uint8_t advance[256];
  uint8_t *alpha; /* 256 * glyph_w * glyph_h, alpha 0..255 */
} tod_font;

int tod_font_init_builtin(tod_font *f);
int tod_font_load_vfs(tod_font *f, const tod_vfs *vfs, const char *s8_path);
void tod_font_free(tod_font *f);
int32_t tod_font_measure_text(const tod_font *f, const char *text, int scale);
void tod_font_draw_text(tod_canvas *c, const tod_font *f, int32_t x, int32_t y,
                        const char *text, uint8_t r, uint8_t g, uint8_t b,
                        uint8_t a, int scale, bool shadow);

#endif
