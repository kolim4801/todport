/* SPDX-License-Identifier: GPL-3.0-or-later */
/* render: draw-list consumption, presentation/caches and media frame display
 * (ARCHITECTURE.md). L0-3: SDL-free ordered scene API, deterministic test
 * pattern, pure-C reference rasterizer and the SDL2 presenter with a GLES2
 * primary and software fallback ("through the same list", ARCHITECTURE.md
 * "Render and media paths"). SDL types never leak past this header. */
#ifndef TOD_RENDER_H
#define TOD_RENDER_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "platform/platform.h" /* tod_window — itself SDL-free */

/* Component id as listed in ARCHITECTURE.md / tod_components(). */
const char *tod_render_component(void);

/* --- Scene API (SDL-free ordered draw list) ---------------------------- */
/* One ordered 2D list: commands draw strictly in submission order and
 * overlapping transparency is never reordered for batching (ARCHITECTURE.md
 * "Render and media paths"). Stable layers, pivots, clipping and blend
 * modes arrive with the sprite slice (L2); L0-3 carries opaque fill rects,
 * enough for the deterministic test-pattern gate. Bounded, no dynamic
 * allocation (D-006 VIM1S budgets). */
#define TOD_SCENE_MAX_CMDS 256

typedef struct {
  int32_t x, y;       /* top-left in logical canvas pixels */
  uint32_t w, h;      /* 0-sized commands are skipped by every consumer */
  uint8_t r, g, b, a; /* a == 255 marks opaque; blending lands with L2 */
} tod_fillrect;

typedef struct {
  tod_fillrect cmds[TOD_SCENE_MAX_CMDS];
  size_t count;
  size_t dropped;
} tod_scene;

void tod_scene_init(tod_scene *s);
/* Appends one fill; drops (and counts) beyond TOD_SCENE_MAX_CMDS. */
void tod_scene_fill(tod_scene *s, int32_t x, int32_t y, uint32_t w,
                    uint32_t h, uint8_t r, uint8_t g, uint8_t b, uint8_t a);

/* Deterministic test pattern: a pure function of (w, h) — identical command
 * bytes on every architecture, no clock, no unseeded RNG. Coverage: a
 * full-canvas background, 32 px colour-band ramp, an LCG rect field with
 * overlaps, 1 px hairlines, the exact last column/row and an inset frame.
 * Every command is opaque, integer-aligned and fully inside bounds so the
 * GLES2 and software paths rasterize identical bytes. Safe for any
 * w, h >= 1 (parts that do not fit a degenerate canvas become skipped
 * zero-size commands); the full coverage shape applies from 320x240 up. */
void tod_scene_test_pattern(tod_scene *s, int32_t w, int32_t h);

/* --- Reference software rasterizer (SDL-free) -------------------------- */
/* Rasterizes the scene into RGBA8 byte-order rows (R, G, B, A per pixel) of
 * stride bytes. Pure and allocation-free; only pixels covered by a command
 * are written, so pre-fill the target for deterministic full-frame hashes.
 * Commands draw in submission order (later fills overwrite). Returns the
 * number of commands drawn. This is the bit-exact oracle for the presenter
 * paths and the headless board gate (L0-7). */
size_t tod_render_sw(const tod_scene *s, uint8_t *rgba, int32_t w, int32_t h,
                     size_t stride);

/* FNV-1a/64 digesting moved to core with L0-5: tod_fnv1a64/tod_hasher live
 * in core/core.h (render keeps no hash primitive of its own). */

/* --- Presenter: GLES2 primary, software fallback ------------------------ */
/* AUTO requests SDL "opengles2" (ARM primary, ARCHITECTURE.md) and falls
 * back to SDL "software" through the same draw list when unavailable. */
typedef enum {
  TOD_RDRV_AUTO = 0,
  TOD_RDRV_GLES2, /* opengles2 only — fail when unavailable */
  TOD_RDRV_SW     /* software only */
} tod_rdrv;

typedef enum tod_display_mode {
  TOD_DISP_SHARP = 0,
  TOD_DISP_LINEAR,
  TOD_DISP_SHARP2X,
  TOD_DISP_CRT,
  TOD_DISP_COUNT
} tod_display_mode;

typedef struct {
  void *renderer; /* SDL_Renderer* — opaque handle */
  int w, h;       /* canvas size, or initial output size without a canvas */
  tod_rdrv requested, active;
  bool vsync;     /* requested for accelerated presentation */
  void *stream_tex;
  int tex_w, tex_h;
  tod_display_mode mode;
  int logical_w, logical_h;
  void *pre_tex;
  int pre_k;
  void *scan_tex, *vig_tex;
  int ovl_w, ovl_h;
  bool stream_linear, sharp_readback;
  bool bloom;
  void *bloom_tex;
  int bloom_w, bloom_h;
  uint8_t *bloom_buf, *bloom_tmp;
} tod_presenter;

const char *tod_rdrv_name(tod_rdrv drv);
const char *tod_display_mode_name(tod_display_mode mode);
bool tod_display_mode_parse(const char *s, tod_display_mode *out);

/* Sets the vsync request for subsequent presenter initialization. */
void tod_presenter_want_vsync(bool enabled);
bool tod_presenter_set_vsync(tod_presenter *p, bool enabled);

/* 0 on success, -1 on failure (logged via tod_log). Honours the dummy video
 * driver so ctest and board smoke runs stay headless. */
int tod_presenter_init(tod_presenter *p, const tod_window *w, tod_rdrv drv);
void tod_presenter_shutdown(tod_presenter *p);
tod_rdrv tod_presenter_active(const tod_presenter *p);
void tod_presenter_set_display(tod_presenter *p, tod_display_mode mode);
void tod_presenter_set_bloom(tod_presenter *p, bool enabled);
bool tod_presenter_bloom(const tod_presenter *p);
tod_display_mode tod_presenter_display(const tod_presenter *p);
void tod_presenter_set_canvas(tod_presenter *p, int w, int h);

/* Consumes the scene: clear, then every fill in submission order with blend
 * mode none (opaque overwrite). No logical scaling — the list addresses the
 * output 1:1, keeping letterboxing a later, explicit stage. */
void tod_presenter_draw(tod_presenter *p, const tod_scene *s);

/* tod_presenter_draw + SDL_RenderPresent. */
void tod_presenter_present(tod_presenter *p, const tod_scene *s);

int tod_presenter_draw_rgba(tod_presenter *p, const uint8_t *rgba,
                            int32_t w, int32_t h, size_t stride);
int tod_presenter_present_rgba(tod_presenter *p, const uint8_t *rgba,
                               int32_t w, int32_t h, size_t stride);

/* Reads the drawn frame back as RGBA8 byte-order rows of stride bytes
 * (little-endian targets, incl. x86_64 and ARM64 VIM1S: SDL ABGR8888 memory
 * layout). Call after tod_presenter_draw and before _present — back buffer
 * contents are undefined after a present. 0 on success, -1 on refusal. */
int tod_presenter_readback(const tod_presenter *p, uint8_t *rgba,
                           size_t stride);

/* Writes RGBA8 rows to a PNG. Returns 0 on success or -1 on failure. */
int tod_presenter_save_png(const uint8_t *rgba, int w, int h, size_t stride,
                           const char *path);

#endif
