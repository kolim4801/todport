/* SPDX-License-Identifier: GPL-3.0-or-later */
/* render (L0-3): SDL-free ordered scene list + deterministic test pattern,
 * pure-C reference rasterizer (bit-exact oracle) and the SDL2 presenter —
 * GLES2 primary with a software fallback consuming the same list
 * (ARCHITECTURE.md "Render and media paths"). SDL usage stays inside this
 * translation unit; the header never leaks SDL types. */
#include "render/render.h"

#include <errno.h>
#include <limits.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(__ARM_NEON) || defined(__aarch64__)
#include <arm_neon.h>
#elif defined(__SSE2__)
#include <emmintrin.h>
#endif

#include <SDL.h>

const char *tod_render_component(void)
{
  return "render";
}

/* --- Scene API ---------------------------------------------------------- */

void tod_scene_init(tod_scene *s)
{
  memset(s, 0, sizeof *s);
}

void tod_scene_fill(tod_scene *s, int32_t x, int32_t y, uint32_t w,
                    uint32_t h, uint8_t r, uint8_t g, uint8_t b, uint8_t a)
{
  tod_fillrect *c;

  if (s->count >= TOD_SCENE_MAX_CMDS) {
    s->dropped++;
    return;
  }
  c = &s->cmds[s->count++];
  c->x = x;
  c->y = y;
  c->w = w;
  c->h = h;
  c->r = r;
  c->g = g;
  c->b = b;
  c->a = a;
}

/* Test-pattern LCG (deterministic unsigned arithmetic, no sim RNG state —
 * project rule 6 keeps this pattern replay-stable on every arch). */
static uint32_t lcg_next(uint32_t *state)
{
  *state = *state * 1664525u + 1013904223u;
  return *state;
}

/* Safe for any w, h >= 1 (zero-sized parts are skipped commands); the full
 * documented coverage shape applies from the main-clamped 320x240 up. */
void tod_scene_test_pattern(tod_scene *s, int32_t w, int32_t h)
{
  const int32_t third = h / 3;
  uint32_t state = 0x544f4431u; /* fixed seed: pure function of (w, h) */
  int64_t x;
  int i;

  tod_scene_init(s);

  /* full-canvas background */
  tod_scene_fill(s, 0, 0, w, h, 16, 16, 24, 255);

  /* top third: 32 px colour-band ramp (int64 loop and ramp: x*255 and the
   * band-stride increment overflow int32 near INT32_MAX widths) */
  for (x = 0; x < w; x += 32) {
    uint32_t bw = ((int64_t)w - x < 32) ? (uint32_t)((int64_t)w - x) : 32;
    tod_scene_fill(s, (int32_t)x, 0, bw, third, (uint8_t)(x & 0xff),
                   (uint8_t)(x * 255 / (w > 1 ? w - 1 : 1)), 0x80, 255);
  }

  /* middle third: LCG rect field with overlaps (opaque overwrite order).
   * Sizes clamp into their region and every modulo operand stays >= 1. */
  for (i = 0; i < 64; i++) {
    uint32_t a = lcg_next(&state), b = lcg_next(&state);
    uint32_t rw = 1 + a % 64u, rh = 1 + b % 64u;
    int32_t rx, ry;

    if (rw > (uint32_t)w)
      rw = (uint32_t)w;
    if (rh > (uint32_t)third)
      rh = (uint32_t)third;
    rx = (int32_t)((a >> 8) % (uint32_t)(w - (int32_t)rw + 1));
    ry = third + (int32_t)((b >> 8) % (uint32_t)(third - (int32_t)rh + 1));
    tod_scene_fill(s, rx, ry, rw, rh, (uint8_t)(a >> 16), (uint8_t)(b >> 16),
                   (uint8_t)((a ^ b) >> 24), 255);
  }

  /* lower third: 1 px hairlines every 4 rows — exact row addressing */
  for (i = 0; i < 16; i++) {
    if (2 * third + i * 4 >= h)
      break; /* degenerate heights: stay in bounds */
    tod_scene_fill(s, 0, 2 * third + i * 4, w, 1,
                   (i & 1) ? 255 : 96, (i & 1) ? 255 : 16,
                   (i & 1) ? 255 : 16, 255);
  }

  /* exact edges: last column and last row */
  tod_scene_fill(s, w - 1, 0, 1, h, 0, 255, 160, 255);
  tod_scene_fill(s, 0, h - 1, w, 1, 0, 255, 160, 255);

  /* inset 1 px frame */
  if (w > 16 && h > 16) {
    tod_scene_fill(s, 8, 8, w - 16, 1, 200, 200, 210, 255);
    tod_scene_fill(s, 8, h - 9, w - 16, 1, 200, 200, 210, 255);
    tod_scene_fill(s, 8, 8, 1, h - 16, 200, 200, 210, 255);
    tod_scene_fill(s, w - 9, 8, 1, h - 16, 200, 200, 210, 255);
  }
}

/* --- Reference rasterizer + digest -------------------------------------- */

size_t tod_render_sw(const tod_scene *s, uint8_t *rgba, int32_t w, int32_t h,
                     size_t stride)
{
  size_t i, drawn = 0;

  for (i = 0; i < s->count; i++) {
    const tod_fillrect *c = &s->cmds[i];
    int64_t x0, y0, x1, y1, yy;

    if (c->w == 0 || c->h == 0)
      continue;
    x0 = c->x < 0 ? 0 : c->x;
    y0 = c->y < 0 ? 0 : c->y;
    x1 = (int64_t)c->x + (int64_t)c->w;
    y1 = (int64_t)c->y + (int64_t)c->h;
    if (x1 > w)
      x1 = w;
    if (y1 > h)
      y1 = h;
    if (x0 >= x1 || y0 >= y1)
      continue; /* empty clip intersection: no out-of-bounds pointer formed */
    for (yy = y0; yy < y1; yy++) {
      uint8_t *px = rgba + (size_t)yy * stride + (size_t)x0 * 4;
      int64_t xx;
      for (xx = x0; xx < x1; xx++) {
        *px++ = c->r;
        *px++ = c->g;
        *px++ = c->b;
        *px++ = c->a;
      }
    }
    drawn++;
  }
  return drawn;
}

/* FNV-1a/64 moved to core (L0-5): tod_fnv1a64/tod_hasher in core/core.h. */

/* --- Presenter ----------------------------------------------------------- */

const char *tod_rdrv_name(tod_rdrv drv)
{
  switch (drv) {
  case TOD_RDRV_GLES2:
    return "gles2";
  case TOD_RDRV_SW:
    return "software";
  default:
    return "auto";
  }
}

static const char *const display_names[TOD_DISP_COUNT] = {
  [TOD_DISP_SHARP] = "sharp",
  [TOD_DISP_LINEAR] = "linear",
  [TOD_DISP_SHARP2X] = "sharp2x",
  [TOD_DISP_CRT] = "crt"
};

const char *tod_display_mode_name(tod_display_mode mode)
{
  if ((unsigned)mode >= TOD_DISP_COUNT)
    mode = TOD_DISP_SHARP2X;
  return display_names[mode];
}

bool tod_display_mode_parse(const char *s, tod_display_mode *out)
{
  static const struct {
    const char *name;
    tod_display_mode mode;
  } aliases[] = {
    {"nearest", TOD_DISP_SHARP}, {"pixel", TOD_DISP_SHARP},
    {"smooth", TOD_DISP_LINEAR}, {"2x", TOD_DISP_SHARP2X},
    {"sharp-bilinear", TOD_DISP_SHARP2X}, {"scanlines", TOD_DISP_CRT}
  };

  if (!s || !out)
    return false;
  for (int i = 0; i < TOD_DISP_COUNT; ++i) {
    if (SDL_strcasecmp(s, display_names[i]) == 0) {
      *out = (tod_display_mode)i;
      return true;
    }
  }
  for (size_t i = 0; i < sizeof aliases / sizeof aliases[0]; ++i) {
    if (SDL_strcasecmp(s, aliases[i].name) == 0) {
      *out = aliases[i].mode;
      return true;
    }
  }
  return false;
}

static SDL_Renderer *try_renderer(SDL_Window *win, const char *driver,
                                  Uint32 flags)
{
  SDL_SetHint(SDL_HINT_RENDER_DRIVER, driver);
  return SDL_CreateRenderer(win, -1, flags);
}

static bool want_vsync;

void tod_presenter_want_vsync(bool enabled)
{
  want_vsync = enabled;
}

bool tod_presenter_set_vsync(tod_presenter *p, bool enabled)
{
  p->vsync = enabled;
#if SDL_VERSION_ATLEAST(2, 0, 18)
  if (p->renderer)
    return SDL_RenderSetVSync((SDL_Renderer *)p->renderer, enabled ? 1 : 0) == 0;
#endif
  return false;
}

int tod_presenter_init(tod_presenter *p, const tod_window *w, tod_rdrv drv)
{
  SDL_Window *win = (SDL_Window *)w->window;
  SDL_Renderer *r = NULL;

  memset(p, 0, sizeof *p);
  p->mode = TOD_DISP_SHARP2X;
  p->vsync = want_vsync;
  if (!win) {
    tod_log(TOD_LOG_ERROR, "presenter: window not initialized");
    return -1;
  }

  if (drv == TOD_RDRV_AUTO || drv == TOD_RDRV_GLES2) {
    Uint32 flags = SDL_RENDERER_ACCELERATED;
    if (p->vsync)
      flags |= SDL_RENDERER_PRESENTVSYNC;
    r = try_renderer(win, "opengles2", flags);
  }
  if (!r && drv == TOD_RDRV_AUTO) /* AUTO fallback, same draw list */
    r = try_renderer(win, "software", 0);
  else if (!r && drv == TOD_RDRV_SW)
    r = try_renderer(win, "software", 0);

  if (!r) {
    tod_log(TOD_LOG_ERROR, "presenter: no renderer for driver %s: %s",
            tod_rdrv_name(drv), SDL_GetError());
    return -1;
  }

  {
    SDL_RendererInfo ri;
    if (SDL_GetRendererInfo(r, &ri) == 0)
      p->active = strcmp(ri.name, "software") == 0 ? TOD_RDRV_SW
                                                   : TOD_RDRV_GLES2;
    else
      p->active = TOD_RDRV_SW;
  }
  p->renderer = r;
  p->requested = drv;
  if (SDL_GetRendererOutputSize(r, &p->w, &p->h) != 0) {
    p->w = w->width;
    p->h = w->height;
  }
  if (drv == TOD_RDRV_AUTO && p->active == TOD_RDRV_SW)
    tod_log(TOD_LOG_WARN, "presenter: GLES2 unavailable, AUTO fell back to "
                          "software (same draw list)");
  tod_log(TOD_LOG_INFO, "presenter: driver %s (requested %s), output %dx%d",
          p->active == TOD_RDRV_SW ? "software" : "opengles2",
          tod_rdrv_name(drv), p->w, p->h);
  return 0;
}

void tod_presenter_shutdown(tod_presenter *p)
{
  if (p->bloom_tex)
    SDL_DestroyTexture(p->bloom_tex);
  free(p->bloom_buf);
  free(p->bloom_tmp);
  if (p->stream_tex)
    SDL_DestroyTexture((SDL_Texture *)p->stream_tex);
  if (p->pre_tex)
    SDL_DestroyTexture((SDL_Texture *)p->pre_tex);
  if (p->scan_tex)
    SDL_DestroyTexture((SDL_Texture *)p->scan_tex);
  if (p->vig_tex)
    SDL_DestroyTexture((SDL_Texture *)p->vig_tex);
  if (p->renderer)
    SDL_DestroyRenderer((SDL_Renderer *)p->renderer);
  memset(p, 0, sizeof *p);
}

tod_rdrv tod_presenter_active(const tod_presenter *p)
{
  return p->active;
}

void tod_presenter_set_bloom(tod_presenter *p, bool enabled)
{
  p->bloom = enabled;
}

bool tod_presenter_bloom(const tod_presenter *p)
{
  return p->bloom;
}

void tod_presenter_set_display(tod_presenter *p, tod_display_mode mode)
{
  p->mode = (unsigned)mode < TOD_DISP_COUNT ? mode : TOD_DISP_SHARP2X;
}

tod_display_mode tod_presenter_display(const tod_presenter *p)
{
  return p->mode;
}

void tod_presenter_set_canvas(tod_presenter *p, int w, int h)
{
  p->logical_w = p->w = w;
  p->logical_h = p->h = h;
}

/* SDL path clip: identical int64 semantics as tod_render_sw, so a huge
 * rect (e.g. w == UINT32_MAX) renders the same bytes on both paths instead
 * of wrapping the SDL_Rect int conversion. */
static void draw_list(SDL_Renderer *r, const tod_scene *s, int pw, int ph)
{
  size_t i;

  SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_NONE);
  SDL_SetRenderDrawColor(r, 0, 0, 0, 255);
  SDL_RenderClear(r);
  for (i = 0; i < s->count; i++) {
    const tod_fillrect *c = &s->cmds[i];
    int64_t x0, y0, x1, y1;
    SDL_Rect rc;

    if (c->w == 0 || c->h == 0)
      continue;
    x0 = c->x < 0 ? 0 : c->x;
    y0 = c->y < 0 ? 0 : c->y;
    x1 = (int64_t)c->x + (int64_t)c->w;
    y1 = (int64_t)c->y + (int64_t)c->h;
    if (x1 > pw)
      x1 = pw;
    if (y1 > ph)
      y1 = ph;
    if (x0 >= x1 || y0 >= y1)
      continue; /* empty clip intersection, same as the oracle */
    rc.x = (int)x0;
    rc.y = (int)y0;
    rc.w = (int)(x1 - x0);
    rc.h = (int)(y1 - y0);
    SDL_SetRenderDrawColor(r, c->r, c->g, c->b, c->a);
    SDL_RenderFillRect(r, &rc);
  }
}

void tod_presenter_draw(tod_presenter *p, const tod_scene *s)
{
  draw_list((SDL_Renderer *)p->renderer, s, p->w, p->h);
}

void tod_presenter_present(tod_presenter *p, const tod_scene *s)
{
  draw_list((SDL_Renderer *)p->renderer, s, p->w, p->h);
  SDL_RenderPresent((SDL_Renderer *)p->renderer);
}

static int set_texture_linear(SDL_Texture *tex, bool linear)
{
#if SDL_VERSION_ATLEAST(2, 0, 12)
  return SDL_SetTextureScaleMode(tex, linear ? SDL_ScaleModeLinear
                                              : SDL_ScaleModeNearest);
#else
  (void)tex;
  (void)linear;
  return 0;
#endif
}

static int draw_crt_overlay(tod_presenter *p, int w, int h);

static int draw_frame(tod_presenter *p, SDL_Texture *tex, int w, int h)
{
  SDL_Renderer *r = p->renderer;
  int k = 1;

  if (p->logical_w > 0 &&
      SDL_RenderSetLogicalSize(r, p->logical_w, p->logical_h) != 0)
    return -1;

  if (p->mode == TOD_DISP_SHARP2X || p->mode == TOD_DISP_CRT) {
    int out_w, out_h;
    if (SDL_GetRendererOutputSize(r, &out_w, &out_h) != 0)
      return -1;
    int kx = out_w / w + (out_w % w > 0);
    int ky = out_h / h + (out_h % h > 0);
    k = kx < ky ? kx : ky;
    if (k < 1)
      k = 1;
    if (k > 8)
      k = 8;
  }

  if (k > 1) {
    SDL_Texture *pre = p->pre_tex;
    if (!pre || p->pre_k != k) {
      if (w > INT_MAX / k || h > INT_MAX / k)
        return -1;
      pre = SDL_CreateTexture(r, SDL_PIXELFORMAT_ABGR8888,
                              SDL_TEXTUREACCESS_TARGET, w * k, h * k);
      if (!pre)
        return -1;
      if (SDL_SetTextureBlendMode(pre, SDL_BLENDMODE_NONE) != 0 ||
          set_texture_linear(pre, true) != 0) {
        SDL_DestroyTexture(pre);
        return -1;
      }
      if (p->pre_tex)
        SDL_DestroyTexture(p->pre_tex);
      p->pre_tex = pre;
      p->pre_k = k;
    }

    if (SDL_RenderSetLogicalSize(r, 0, 0) != 0)
      return -1;
    int result = SDL_SetRenderTarget(r, pre);
    if (result == 0) {
      if (set_texture_linear(tex, false) != 0 ||
          SDL_RenderCopy(r, tex, NULL, NULL) != 0)
        result = -1;
      if (SDL_SetRenderTarget(r, NULL) != 0)
        return -1;
    }
    if (p->logical_w > 0 &&
        SDL_RenderSetLogicalSize(r, p->logical_w, p->logical_h) != 0)
      return -1;
    if (result != 0 || SDL_RenderCopy(r, pre, NULL, NULL) != 0)
      return -1;
  } else if (set_texture_linear(tex, p->mode != TOD_DISP_SHARP) != 0 ||
             SDL_RenderCopy(r, tex, NULL, NULL) != 0) {
    return -1;
  }

  return 0;
}

static int upload_rgba_texture(SDL_Texture *tex, const uint8_t *rgba,
                               int w, int h, size_t stride)
{
  void *dst;
  int pitch;

  if (SDL_LockTexture(tex, NULL, &dst, &pitch) != 0)
    return SDL_UpdateTexture(tex, NULL, rgba, (int)stride);

  if (pitch <= 0) {
    SDL_UnlockTexture(tex);
    return -1;
  }
  if (pitch == (int)stride && (size_t)w * 4u == stride) {
    memcpy(dst, rgba, (size_t)h * stride);
  } else {
    size_t width = (size_t)w * 4u;
    if (width > (size_t)pitch)
      width = (size_t)pitch;
    for (int y = 0; y < h; ++y)
      memcpy((uint8_t *)dst + (size_t)y * (size_t)pitch,
             rgba + (size_t)y * stride, width);
  }
  SDL_UnlockTexture(tex);
  return 0;
}

#if defined(__ARM_NEON) || defined(__aarch64__) || defined(__SSE2__)
static void bloom_blur4(uint8_t *dst, const uint8_t *a, const uint8_t *m,
                        const uint8_t *b)
{
#if defined(__ARM_NEON) || defined(__aarch64__)
  uint8x16_t av = vld1q_u8(a), mv = vld1q_u8(m), bv = vld1q_u8(b);
  uint16x8_t lo = vaddq_u16(vaddq_u16(vmovl_u8(vget_low_u8(av)), vmovl_u8(vget_low_u8(bv))), vshlq_n_u16(vmovl_u8(vget_low_u8(mv)), 1));
  uint16x8_t hi = vaddq_u16(vaddq_u16(vmovl_u8(vget_high_u8(av)), vmovl_u8(vget_high_u8(bv))), vshlq_n_u16(vmovl_u8(vget_high_u8(mv)), 1));
  const uint8_t alpha[16] = {0,0,0,255,0,0,0,255,0,0,0,255,0,0,0,255};
  vst1q_u8(dst, vorrq_u8(vcombine_u8(vshrn_n_u16(lo, 2), vshrn_n_u16(hi, 2)), vld1q_u8(alpha)));
#else
  __m128i av = _mm_loadu_si128((const __m128i *)a), mv = _mm_loadu_si128((const __m128i *)m), bv = _mm_loadu_si128((const __m128i *)b);
  __m128i z = _mm_setzero_si128();
  __m128i lo = _mm_add_epi16(_mm_add_epi16(_mm_unpacklo_epi8(av, z), _mm_unpacklo_epi8(bv, z)), _mm_slli_epi16(_mm_unpacklo_epi8(mv, z), 1));
  __m128i hi = _mm_add_epi16(_mm_add_epi16(_mm_unpackhi_epi8(av, z), _mm_unpackhi_epi8(bv, z)), _mm_slli_epi16(_mm_unpackhi_epi8(mv, z), 1));
  __m128i out = _mm_packus_epi16(_mm_srli_epi16(lo, 2), _mm_srli_epi16(hi, 2));
  _mm_storeu_si128((__m128i *)dst, _mm_or_si128(out, _mm_set1_epi32((int)0xff000000u)));
#endif
}
#endif

static int draw_bloom_overlay(tod_presenter *p, const uint8_t *rgba,
                              int w, int h, size_t stride)
{
  int bw = w >= 8 ? w / 8 : 1, bh = h >= 8 ? h / 8 : 1;
  if (!p->bloom_tex || p->bloom_w != bw || p->bloom_h != bh) {
    if ((size_t)bw > SIZE_MAX / 4u / (size_t)bh || bw > INT_MAX / 4)
      return -1;
    size_t bytes = (size_t)bw * (size_t)bh * 4u;
    uint8_t *buf = malloc(bytes), *tmp = malloc(bytes);
    SDL_Texture *tex = SDL_CreateTexture(p->renderer, SDL_PIXELFORMAT_ABGR8888,
                                         SDL_TEXTUREACCESS_STREAMING, bw, bh);
    if (!buf || !tmp || !tex || SDL_SetTextureBlendMode(tex, SDL_BLENDMODE_ADD) != 0 ||
        set_texture_linear(tex, true) != 0) {
      free(buf);
      free(tmp);
      if (tex) SDL_DestroyTexture(tex);
      return -1;
    }
    if (p->bloom_tex) SDL_DestroyTexture(p->bloom_tex);
    free(p->bloom_buf);
    free(p->bloom_tmp);
    p->bloom_tex = tex;
    p->bloom_buf = buf;
    p->bloom_tmp = tmp;
    p->bloom_w = bw;
    p->bloom_h = bh;
  }
  for (int y = 0; y < bh; ++y) {
    int y0 = y * 8 + 2, y1 = y * 8 + 6;
    if (y0 >= h) y0 = h - 1;
    if (y1 >= h) y1 = h - 1;
    const uint8_t *row0 = rgba + (size_t)y0 * stride;
    const uint8_t *row1 = rgba + (size_t)y1 * stride;
    for (int x = 0; x < bw; ++x) {
      unsigned sum[3] = {0, 0, 0};
      for (int sx = 0; sx < 2; ++sx) {
        int xx = x * 8 + (sx ? 6 : 2);
        if (xx >= w) xx = w - 1;
        size_t offset = (size_t)xx * 4u;
        for (int c = 0; c < 3; ++c) sum[c] += row0[offset + (size_t)c] + row1[offset + (size_t)c];
      }
      unsigned lum = 0;
      for (int c = 0; c < 3; ++c) {
        sum[c] /= 4;
        if (sum[c] > lum) lum = sum[c];
      }
      unsigned excess = lum > 112u ? lum - 112u : 0u;
      unsigned strength = (excess * excess * 215u) / (143u * 143u);
      if (strength > 255u) strength = 255u;
      if (y >= bh - (int)((int64_t)bh * 120 / h)) strength /= 3u;
      uint8_t *dst = p->bloom_buf + ((size_t)y * (size_t)bw + (size_t)x) * 4u;
      for (int c = 0; c < 3; ++c) dst[c] = (uint8_t)(sum[c] * strength >> 8);
      dst[3] = 255;
    }
  }
  for (int pass = 0; pass < 3; ++pass) {
    for (int y = 0; y < bh; ++y) for (int x = 0; x < bw; ++x) {
#if defined(__ARM_NEON) || defined(__aarch64__) || defined(__SSE2__)
      if (x > 0 && bw - x > 4) {
        size_t mid = ((size_t)y * (size_t)bw + (size_t)x) * 4u;
        bloom_blur4(p->bloom_tmp + mid, p->bloom_buf + mid - 4,
                    p->bloom_buf + mid, p->bloom_buf + mid + 4);
        x += 3;
        continue;
      }
#endif
      int lo = x > 0 ? x - 1 : x;
      int hi = x + 1 < bw ? x + 1 : x;
      size_t mid = ((size_t)y * (size_t)bw + (size_t)x) * 4u;
      size_t a = ((size_t)y * (size_t)bw + (size_t)lo) * 4u;
      size_t b = ((size_t)y * (size_t)bw + (size_t)hi) * 4u;
      for (int c = 0; c < 3; ++c)
        p->bloom_tmp[mid + (size_t)c] = (uint8_t)((p->bloom_buf[a + (size_t)c] + 2u * p->bloom_buf[mid + (size_t)c] + p->bloom_buf[b + (size_t)c]) >> 2);
      p->bloom_tmp[mid + 3] = 255;
    }
    for (int y = 0; y < bh; ++y) for (int x = 0; x < bw; ++x) {
#if defined(__ARM_NEON) || defined(__aarch64__) || defined(__SSE2__)
      if (bw - x >= 4) {
        int lo = y > 0 ? y - 1 : y, hi = y + 1 < bh ? y + 1 : y;
        size_t mid = ((size_t)y * (size_t)bw + (size_t)x) * 4u;
        size_t a = ((size_t)lo * (size_t)bw + (size_t)x) * 4u;
        size_t b = ((size_t)hi * (size_t)bw + (size_t)x) * 4u;
        bloom_blur4(p->bloom_buf + mid, p->bloom_tmp + a,
                    p->bloom_tmp + mid, p->bloom_tmp + b);
        x += 3;
        continue;
      }
#endif
      int lo = y > 0 ? y - 1 : y;
      int hi = y + 1 < bh ? y + 1 : y;
      size_t mid = ((size_t)y * (size_t)bw + (size_t)x) * 4u;
      size_t a = ((size_t)lo * (size_t)bw + (size_t)x) * 4u;
      size_t b = ((size_t)hi * (size_t)bw + (size_t)x) * 4u;
      for (int c = 0; c < 3; ++c)
        p->bloom_buf[mid + (size_t)c] = (uint8_t)((p->bloom_tmp[a + (size_t)c] + 2u * p->bloom_tmp[mid + (size_t)c] + p->bloom_tmp[b + (size_t)c]) >> 2);
      p->bloom_buf[mid + 3] = 255;
    }
  }
  if (upload_rgba_texture(p->bloom_tex, p->bloom_buf, bw, bh,
                          (size_t)bw * 4u) != 0 ||
      SDL_RenderCopy(p->renderer, p->bloom_tex, NULL, NULL) != 0)
    return -1;
  return 0;
}

static int draw_crt_overlay(tod_presenter *p, int w, int h)
{
  SDL_Renderer *r = p->renderer;
  const int logical_w = p->logical_w, logical_h = p->logical_h;
  SDL_Texture *scan = NULL, *vig = NULL;
  int out_w, out_h;
  int result = -1;

  if (SDL_RenderSetLogicalSize(r, 0, 0) != 0 ||
      SDL_GetRendererOutputSize(r, &out_w, &out_h) != 0)
    goto restore;

  const double sx = out_w / (double)w, sy = out_h / (double)h;
  const double scale = sx < sy ? sx : sy;
  const int dw = (int)(w * scale + 0.5), dh = (int)(h * scale + 0.5);
  const SDL_Rect dst = {(out_w - dw) / 2, (out_h - dh) / 2, dw, dh};

  if (!p->scan_tex || !p->vig_tex || p->ovl_w != w || p->ovl_h != h) {
    static const Uint32 scan_rows[] = {0, 0, 64u << 24, 120u << 24};
    enum { VIG_W = 64, VIG_H = 48 };
    Uint32 vig_pixels[VIG_H][VIG_W];
    const double cx = (VIG_W - 1) / 2.0, cy = (VIG_H - 1) / 2.0;
    const double corner_dist_sq = cx * cx + cy * cy;

    if (p->scan_tex)
      SDL_DestroyTexture(p->scan_tex);
    if (p->vig_tex)
      SDL_DestroyTexture(p->vig_tex);
    p->scan_tex = p->vig_tex = NULL;
    p->ovl_w = w;
    p->ovl_h = h;

    if (h > INT_MAX / 4)
      goto restore;
    const int scan_h = h * 4;
    scan = SDL_CreateTexture(r, SDL_PIXELFORMAT_ARGB8888,
                             SDL_TEXTUREACCESS_STATIC, 1, scan_h);
    vig = SDL_CreateTexture(r, SDL_PIXELFORMAT_ARGB8888,
                            SDL_TEXTUREACCESS_STATIC, VIG_W, VIG_H);
    if (!scan || !vig ||
        SDL_SetTextureBlendMode(scan, SDL_BLENDMODE_BLEND) != 0 ||
        SDL_SetTextureBlendMode(vig, SDL_BLENDMODE_BLEND) != 0 ||
        set_texture_linear(scan, true) != 0 ||
        set_texture_linear(vig, true) != 0)
      goto restore;

    Uint32 *scan_pixels = SDL_calloc((size_t)scan_h, sizeof *scan_pixels);
    if (!scan_pixels)
      goto restore;
    for (int y = 0; y < scan_h; y++)
      scan_pixels[y] = scan_rows[y % 4];
    const int scan_result = SDL_UpdateTexture(scan, NULL, scan_pixels,
                                             sizeof *scan_pixels);
    SDL_free(scan_pixels);
    if (scan_result != 0)
      goto restore;

    for (int y = 0; y < VIG_H; y++) {
      for (int x = 0; x < VIG_W; x++) {
        const double dx = x - cx, dy = y - cy;
        const double t_sq = (dx * dx + dy * dy) / corner_dist_sq;
        const int alpha = (int)(95.0 * t_sq);
        vig_pixels[y][x] = (Uint32)alpha << 24;
      }
    }
    if (SDL_UpdateTexture(vig, NULL, vig_pixels, sizeof vig_pixels[0]) != 0)
      goto restore;

    p->scan_tex = scan;
    p->vig_tex = vig;
    scan = vig = NULL;
  }

  if (SDL_RenderCopy(r, p->scan_tex, NULL, &dst) == 0 &&
      SDL_RenderCopy(r, p->vig_tex, NULL, &dst) == 0)
    result = 0;

restore:
  if (scan)
    SDL_DestroyTexture(scan);
  if (vig)
    SDL_DestroyTexture(vig);
  if (SDL_RenderSetLogicalSize(r, logical_w, logical_h) != 0)
    result = -1;
  return result;
}

int tod_presenter_draw_rgba(tod_presenter *p, const uint8_t *rgba,
                            int32_t w, int32_t h, size_t stride)
{
  if (!p || !p->renderer || !rgba || w <= 0 || h <= 0 ||
      stride > INT_MAX || stride / 4u < (size_t)w)
    return -1;

  SDL_Renderer *r = p->renderer;
  SDL_Texture *tex = p->stream_tex;
  if (!tex || p->tex_w != w || p->tex_h != h) {
    tex = SDL_CreateTexture(r, SDL_PIXELFORMAT_ABGR8888,
                            SDL_TEXTUREACCESS_STREAMING, w, h);
    if (!tex)
      return -1;
    if (SDL_SetTextureBlendMode(tex, SDL_BLENDMODE_NONE) != 0) {
      SDL_DestroyTexture(tex);
      return -1;
    }
    if (p->stream_tex)
      SDL_DestroyTexture((SDL_Texture *)p->stream_tex);
    if (p->pre_tex) {
      SDL_DestroyTexture(p->pre_tex);
      p->pre_tex = NULL;
    }
    p->stream_tex = tex;
    p->tex_w = w;
    p->tex_h = h;
  }

  if (upload_rgba_texture(tex, rgba, w, h, stride) != 0 ||
      SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_NONE) != 0 ||
      SDL_SetRenderDrawColor(r, 0, 0, 0, 255) != 0 ||
      SDL_RenderClear(r) != 0 ||
      draw_frame(p, tex, w, h) != 0 ||
      (p->bloom && draw_bloom_overlay(p, rgba, w, h, stride) != 0) ||
      (p->mode == TOD_DISP_CRT && draw_crt_overlay(p, w, h) != 0))
    return -1;
  return 0;
}

int tod_presenter_present_rgba(tod_presenter *p, const uint8_t *rgba,
                               int32_t w, int32_t h, size_t stride)
{
  if (tod_presenter_draw_rgba(p, rgba, w, h, stride) != 0)
    return -1;
  SDL_RenderPresent((SDL_Renderer *)p->renderer);
  return 0;
}

int tod_presenter_readback(const tod_presenter *p, uint8_t *rgba,
                           size_t stride)
{
  if (SDL_RenderReadPixels((SDL_Renderer *)p->renderer, NULL,
                           SDL_PIXELFORMAT_ABGR8888, rgba,
                           (int)stride) != 0) {
    tod_log(TOD_LOG_ERROR, "readback: %s", SDL_GetError());
    return -1;
  }
  return 0;
}

static void png_be32(uint8_t dst[4], uint32_t value)
{
  dst[0] = (uint8_t)(value >> 24);
  dst[1] = (uint8_t)(value >> 16);
  dst[2] = (uint8_t)(value >> 8);
  dst[3] = (uint8_t)value;
}

static void png_crc_table(uint32_t table[256])
{
  for (uint32_t i = 0; i < 256; ++i) {
    uint32_t crc = i;
    for (int bit = 0; bit < 8; ++bit)
      crc = (crc >> 1) ^ ((crc & 1u) ? UINT32_C(0xedb88320) : 0u);
    table[i] = crc;
  }
}

static bool png_chunk(FILE *file, const uint32_t table[256], const char *type,
                      const uint8_t *data, size_t size)
{
  uint8_t field[4];
  uint32_t crc = UINT32_MAX;

  for (size_t i = 0; i < 4; ++i)
    crc = table[(crc ^ (uint8_t)type[i]) & 255u] ^ (crc >> 8);
  for (size_t i = 0; i < size; ++i)
    crc = table[(crc ^ data[i]) & 255u] ^ (crc >> 8);

  png_be32(field, (uint32_t)size);
  if (fwrite(field, 1, sizeof field, file) != sizeof field ||
      fwrite(type, 1, 4, file) != 4 ||
      (size && fwrite(data, 1, size, file) != size))
    return false;
  png_be32(field, crc ^ UINT32_MAX);
  return fwrite(field, 1, sizeof field, file) == sizeof field;
}

int tod_presenter_save_png(const uint8_t *rgba, int w, int h, size_t stride,
                           const char *path)
{
  static const uint8_t signature[] = {137, 80, 78, 71, 13, 10, 26, 10};
  static const uint8_t zlib_header[] = {0x78, 0x01};
  uint8_t ihdr[13] = {[8] = 8, [9] = 6}; /* 8-bit RGBA */
  uint8_t block[5 + 32768];
  uint8_t adler[4];
  uint32_t table[256];
  uint32_t a = 1, b = 0;
  int row = 0;
  size_t offset = 0;

  if (!rgba || !path || w <= 0 || h <= 0 || stride / 4u < (size_t)w) {
    errno = EINVAL;
    return -1;
  }
  const size_t row_bytes = (size_t)w * 4u;
  if ((size_t)(h - 1) > (SIZE_MAX - row_bytes) / stride) {
    errno = EINVAL;
    return -1;
  }

  FILE *file = fopen(path, "wbx");
  if (!file)
    return -1;

  png_crc_table(table);
  png_be32(ihdr, (uint32_t)w);
  png_be32(ihdr + 4, (uint32_t)h);
  if (fwrite(signature, 1, sizeof signature, file) != sizeof signature ||
      !png_chunk(file, table, "IHDR", ihdr, sizeof ihdr) ||
      !png_chunk(file, table, "IDAT", zlib_header, sizeof zlib_header))
    goto error;

  /* The IDAT payloads together form one zlib stream. */
  while (row < h) {
    size_t used = 5;
    while (used < sizeof block && row < h) {
      if (offset == 0) {
        block[used++] = 0; /* PNG filter type None */
        ++offset;
      }
      const size_t pixel_offset = offset - 1;
      size_t count = row_bytes - pixel_offset;
      if (count > sizeof block - used)
        count = sizeof block - used;
      memcpy(block + used, rgba + (size_t)row * stride + pixel_offset, count);
      used += count;
      offset += count;
      if (offset - 1 == row_bytes) {
        ++row;
        offset = 0;
      }
    }

    const uint16_t len = (uint16_t)(used - 5);
    const uint16_t nlen = (uint16_t)~len;
    block[0] = (uint8_t)(row == h);
    block[1] = (uint8_t)len;
    block[2] = (uint8_t)(len >> 8);
    block[3] = (uint8_t)nlen;
    block[4] = (uint8_t)(nlen >> 8);
    for (size_t i = 5; i < used; ++i) {
      a += block[i];
      if (a >= 65521u)
        a -= 65521u;
      b += a;
      if (b >= 65521u)
        b -= 65521u;
    }
    if (!png_chunk(file, table, "IDAT", block, used))
      goto error;
  }

  png_be32(adler, (b << 16) | a);
  if (!png_chunk(file, table, "IDAT", adler, sizeof adler) ||
      !png_chunk(file, table, "IEND", NULL, 0))
    goto error;
  if (fclose(file) == 0)
    return 0;
  goto remove_partial;

error:
  fclose(file);
remove_partial:
  remove(path);
  errno = EIO;
  return -1;
}
