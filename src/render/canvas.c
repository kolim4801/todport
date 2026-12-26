/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "render/canvas.h"

#include <stdlib.h>
#include <string.h>

#if defined(__ARM_NEON) || defined(__aarch64__)
#include <arm_neon.h>
#elif defined(__SSE2__)
#include <emmintrin.h>
#endif

typedef struct {
  int64_t x0, y0, x1, y1;
} canvas_clip;

static bool clip_rect(const tod_canvas *c, int64_t x, int64_t y,
                      int64_t w, int64_t h, canvas_clip *clip)
{
  if (!c || !c->rgba || w <= 0 || h <= 0)
    return false;

  *clip = (canvas_clip){
    x < 0 ? 0 : x,
    y < 0 ? 0 : y,
    x + w > c->w ? c->w : x + w,
    y + h > c->h ? c->h : y + h
  };
  return clip->x0 < clip->x1 && clip->y0 < clip->y1;
}

int tod_canvas_init(tod_canvas *c, int32_t w, int32_t h)
{
  if (!c || w <= 0 || h <= 0 || w > 4096 || h > 4096)
    return -1;

  size_t stride = (size_t)w * 4u;
  uint8_t *rgba = calloc((size_t)h, stride);
  if (!rgba)
    return -1;
  *c = (tod_canvas){rgba, w, h, stride};
  return 0;
}

void tod_canvas_free(tod_canvas *c)
{
  if (c) {
    free(c->rgba);
    *c = (tod_canvas){0};
  }
}

static void fill_span(uint8_t *dst, size_t count, const uint8_t color[4])
{
  uint32_t px;
  memcpy(&px, color, sizeof px);
  uint64_t px2 = (uint64_t)px | ((uint64_t)px << 32);
  if (color[0] == color[1] && color[0] == color[2] && color[0] == color[3]) {
    memset(dst, color[0], count * 4u);
    return;
  }
  while (count >= 2u) {
    memcpy(dst, &px2, sizeof px2);
    dst += 8;
    count -= 2u;
  }
  if (count)
    memcpy(dst, &px, sizeof px);
}

void tod_canvas_clear(tod_canvas *c, uint8_t r, uint8_t g, uint8_t b, uint8_t a)
{
  if (!c || !c->rgba)
    return;
  const uint8_t color[] = {r, g, b, a};
  for (int32_t y = 0; y < c->h; y++) {
    uint8_t *dst = c->rgba + (size_t)y * c->stride;
    if (c->w > 0)
      fill_span(dst, (size_t)c->w, color);
  }
}

static inline unsigned div255(unsigned x)
{
  return ((x + 128u) * 257u) >> 16;
}

/* Source over with straight (unassociated) RGBA on both sides. */
static void blend_pixel(uint8_t *dst, const uint8_t color[4])
{
  if (dst[3] == 255u) {
    unsigned a = color[3], inv = 255u - a;
    for (size_t i = 0; i < 3; i++)
      dst[i] = (uint8_t)div255(color[i] * a + dst[i] * inv);
    return;
  }
  unsigned src_weight = color[3] * 255u;
  unsigned dst_weight = dst[3] * (255u - color[3]);
  unsigned total = src_weight + dst_weight;
  for (size_t i = 0; i < 3; i++)
    dst[i] = (uint8_t)((color[i] * src_weight + dst[i] * dst_weight +
                        total / 2u) / total);
  dst[3] = (uint8_t)div255(total);
}

static void fill_rect(tod_canvas *c, int64_t x, int64_t y, int64_t w,
                      int64_t h, const uint8_t color[4])
{
  canvas_clip clip;
  if (!color[3] || !clip_rect(c, x, y, w, h, &clip))
    return;

  unsigned a = color[3], inv = 255u - a;
  unsigned weighted[3] = {color[0] * a, color[1] * a, color[2] * a};
  for (int64_t yy = clip.y0; yy < clip.y1; yy++) {
    uint8_t *dst = c->rgba + (size_t)yy * c->stride + (size_t)clip.x0 * 4u;
    if (a == 255u) {
      fill_span(dst, (size_t)(clip.x1 - clip.x0), color);
      continue;
    }
    int64_t xx = clip.x0;
#if defined(__ARM_NEON) || defined(__aarch64__) || defined(__SSE2__)
    const uint16_t weights[8] = {(uint16_t)weighted[0], (uint16_t)weighted[1],
                                 (uint16_t)weighted[2], 0, (uint16_t)weighted[0],
                                 (uint16_t)weighted[1], (uint16_t)weighted[2], 0};
    for (; clip.x1 - xx >= 4; xx += 4, dst += 16) {
      if (dst[3] != 255u || dst[7] != 255u || dst[11] != 255u || dst[15] != 255u) {
        for (size_t i = 0; i < 16; i += 4) blend_pixel(dst + i, color);
        continue;
      }
#if defined(__ARM_NEON) || defined(__aarch64__)
      uint8x16_t pixels = vld1q_u8(dst);
      uint16x8_t weight = vld1q_u16(weights);
      uint16x8_t lo = vaddq_u16(vmulq_n_u16(vmovl_u8(vget_low_u8(pixels)), (uint16_t)inv), weight);
      uint16x8_t hi = vaddq_u16(vmulq_n_u16(vmovl_u8(vget_high_u8(pixels)), (uint16_t)inv), weight);
      lo = vaddq_u16(lo, vdupq_n_u16(128));
      hi = vaddq_u16(hi, vdupq_n_u16(128));
      lo = vshrq_n_u16(vaddq_u16(lo, vshrq_n_u16(lo, 8)), 8);
      hi = vshrq_n_u16(vaddq_u16(hi, vshrq_n_u16(hi, 8)), 8);
      uint8x16_t out = vcombine_u8(vmovn_u16(lo), vmovn_u16(hi));
      const uint8_t alpha[16] = {0,0,0,255,0,0,0,255,0,0,0,255,0,0,0,255};
      vst1q_u8(dst, vorrq_u8(out, vld1q_u8(alpha)));
#else
      __m128i pixels = _mm_loadu_si128((const __m128i *)dst);
      __m128i zero = _mm_setzero_si128(), weight = _mm_loadu_si128((const __m128i *)weights);
      __m128i factor = _mm_set1_epi16((short)inv), bias = _mm_set1_epi16(128);
      __m128i lo = _mm_add_epi16(_mm_mullo_epi16(_mm_unpacklo_epi8(pixels, zero), factor), weight);
      __m128i hi = _mm_add_epi16(_mm_mullo_epi16(_mm_unpackhi_epi8(pixels, zero), factor), weight);
      lo = _mm_add_epi16(lo, bias); hi = _mm_add_epi16(hi, bias);
      lo = _mm_srli_epi16(_mm_add_epi16(lo, _mm_srli_epi16(lo, 8)), 8);
      hi = _mm_srli_epi16(_mm_add_epi16(hi, _mm_srli_epi16(hi, 8)), 8);
      __m128i out = _mm_or_si128(_mm_packus_epi16(lo, hi), _mm_set1_epi32((int)0xff000000u));
      _mm_storeu_si128((__m128i *)dst, out);
#endif
    }
#endif
    for (; xx < clip.x1; xx++, dst += 4) {
      if (dst[3] == 255u) {
        for (size_t i = 0; i < 3; i++)
          dst[i] = (uint8_t)div255(weighted[i] + dst[i] * inv);
      } else {
        blend_pixel(dst, color);
      }
    }
  }
}

void tod_canvas_fill_rect(tod_canvas *c, int32_t x, int32_t y, int32_t w,
                          int32_t h, uint8_t r, uint8_t g, uint8_t b, uint8_t a)
{
  const uint8_t color[] = {r, g, b, a};
  fill_rect(c, x, y, w, h, color);
}

void tod_canvas_frame_rect(tod_canvas *c, int32_t x, int32_t y, int32_t w,
                           int32_t h, uint8_t r, uint8_t g, uint8_t b, uint8_t a)
{
  const uint8_t color[] = {r, g, b, a};
  if (w <= 0 || h <= 0)
    return;

  fill_rect(c, x, y, w, 1, color);
  if (h > 1)
    fill_rect(c, x, (int64_t)y + h - 1, w, 1, color);
  fill_rect(c, x, (int64_t)y + 1, 1, (int64_t)h - 2, color);
  if (w > 1)
    fill_rect(c, (int64_t)x + w - 1, (int64_t)y + 1, 1, (int64_t)h - 2, color);
}

static void blit_rgba_scaled(tod_canvas *c, int64_t x, int64_t y,
                             const uint8_t *rgba, int32_t w, int32_t h, size_t stride,
                             bool additive, uint8_t alpha_scale, const uint8_t tint[3],
                             const uint16_t *row_min_x, const uint16_t *row_max_x)
{
  canvas_clip clip;
  if (!rgba || !alpha_scale || !clip_rect(c, x, y, w, h, &clip) ||
      stride / 4u < (size_t)w ||
      (size_t)(h - 1) > (SIZE_MAX - (size_t)w * 4u) / stride)
    return;

  bool untinted = !tint || (tint[0] == 255u && tint[1] == 255u && tint[2] == 255u);
  for (int64_t yy = clip.y0; yy < clip.y1; yy++) {
    size_t sy = (size_t)(yy - y);
    int64_t row_x0 = clip.x0, row_x1 = clip.x1;
    if (row_min_x && row_max_x) {
      int64_t rx0 = x + row_min_x[sy], rx1 = x + row_max_x[sy];
      if (row_x0 < rx0) row_x0 = rx0;
      if (row_x1 > rx1) row_x1 = rx1;
      if (row_x0 >= row_x1) continue;
    }
    const uint8_t *src = rgba + sy * stride + (size_t)(row_x0 - x) * 4u;
    uint8_t *dst = c->rgba + (size_t)yy * c->stride + (size_t)row_x0 * 4u;
    if (!additive && untinted && alpha_scale == 255u) {
      int64_t xx = row_x0;
#if (defined(__ARM_NEON) || defined(__aarch64__)) && \
    defined(__BYTE_ORDER__) && __BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__
      for (; row_x1 - xx >= 4; xx += 4, src += 16, dst += 16) {
        uint8x16_t v = vld1q_u8(src);
        uint32x4_t a = vshrq_n_u32(vreinterpretq_u32_u8(v), 24);
#if defined(__aarch64__)
        if (vmaxvq_u32(a) == 0u)
          continue;
        if (vminvq_u32(a) == 255u) {
#else
        uint32x2_t max2 = vpmax_u32(vget_low_u32(a), vget_high_u32(a));
        uint32x2_t min2 = vpmin_u32(vget_low_u32(a), vget_high_u32(a));
        if (vget_lane_u32(vpmax_u32(max2, max2), 0) == 0u)
          continue;
        if (vget_lane_u32(vpmin_u32(min2, min2), 0) == 255u) {
#endif
          vst1q_u8(dst, v);
        } else {
          for (size_t i = 0; i < 16u; i += 4u) {
            if (src[i + 3u] == 255u)
              memcpy(dst + i, src + i, 4u);
            else if (src[i + 3u])
              blend_pixel(dst + i, src + i);
          }
        }
      }
#elif defined(__SSE2__)
      for (; row_x1 - xx >= 4; xx += 4, src += 16, dst += 16) {
        __m128i v = _mm_loadu_si128((const __m128i *)src);
        __m128i alpha = _mm_srli_epi32(v, 24);
        int transparent = _mm_movemask_epi8(_mm_cmpeq_epi32(alpha, _mm_setzero_si128()));
        if (transparent == 0xffff) continue;
        if (_mm_movemask_epi8(_mm_cmpeq_epi32(alpha, _mm_set1_epi32(255))) == 0xffff)
          _mm_storeu_si128((__m128i *)dst, v);
        else for (size_t i = 0; i < 16; i += 4) {
          if (src[i + 3] == 255u) memcpy(dst + i, src + i, 4);
          else if (src[i + 3]) blend_pixel(dst + i, src + i);
        }
      }
#else
      for (; row_x1 - xx >= 2; xx += 2, src += 8, dst += 8) {
        uint64_t p2;
        memcpy(&p2, src, sizeof p2);
        if ((src[3] | src[7]) == 0u)
          continue;
        if ((src[3] & src[7]) == 255u) {
          memcpy(dst, &p2, sizeof p2);
        } else {
          for (size_t i = 0; i < 8u; i += 4u) {
            if (src[i + 3u] == 255u)
              memcpy(dst + i, src + i, 4u);
            else if (src[i + 3u])
              blend_pixel(dst + i, src + i);
          }
        }
      }
#endif
      for (; xx < row_x1; xx++, src += 4, dst += 4) {
        if (src[3] == 255u)
          memcpy(dst, src, 4u);
        else if (src[3])
          blend_pixel(dst, src);
      }
      continue;
    }
    if (!additive && untinted) {
      int64_t xx = row_x0;
#if ((defined(__ARM_NEON) || defined(__aarch64__)) && defined(__BYTE_ORDER__) && __BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__) || defined(__SSE2__)
      for (; row_x1 - xx >= 4; xx += 4, src += 16, dst += 16) {
#if defined(__ARM_NEON) || defined(__aarch64__)
        uint32x4_t alphas = vshrq_n_u32(vreinterpretq_u32_u8(vld1q_u8(src)), 24);
        uint32x2_t max2 = vpmax_u32(vget_low_u32(alphas), vget_high_u32(alphas));
        if (vget_lane_u32(vpmax_u32(max2, max2), 0) == 0u) continue;
#else
        __m128i alphas = _mm_srli_epi32(_mm_loadu_si128((const __m128i *)src), 24);
        if (_mm_movemask_epi8(_mm_cmpeq_epi32(alphas, _mm_setzero_si128())) == 0xffff) continue;
#endif
        for (size_t i = 0; i < 16; i += 4) {
          unsigned sa = div255(src[i + 3] * alpha_scale);
          if (sa) {
            uint8_t scaled[4] = {src[i], src[i + 1], src[i + 2], (uint8_t)sa};
            blend_pixel(dst + i, scaled);
          }
        }
      }
#endif
      for (; row_x1 - xx >= 2; xx += 2, src += 8, dst += 8) {
        if ((src[3] | src[7]) == 0u)
          continue;
        for (size_t i = 0; i < 8u; i += 4u) {
          unsigned sa = div255(src[i + 3u] * alpha_scale);
          if (sa) {
            uint8_t scaled[4] = {src[i], src[i + 1u], src[i + 2u], (uint8_t)sa};
            blend_pixel(dst + i, scaled);
          }
        }
      }
      for (; xx < row_x1; xx++, src += 4, dst += 4) {
        unsigned sa = div255(src[3] * alpha_scale);
        if (sa) {
          uint8_t scaled[4] = {src[0], src[1], src[2], (uint8_t)sa};
          blend_pixel(dst, scaled);
        }
      }
      continue;
    }
    for (int64_t xx = row_x0; xx < row_x1; xx++, src += 4, dst += 4) {
      unsigned sa = src[3];
      if (!sa)
        continue;
      if (alpha_scale < 255u) {
        sa = div255(sa * alpha_scale);
        if (!sa)
          continue;
      }
      uint8_t tinted[4] = {src[0], src[1], src[2], (uint8_t)sa};
      if (tint) {
        for (size_t i = 0; i < 3; i++)
          tinted[i] = (uint8_t)div255((unsigned)src[i] * tint[i]);
      }

      if (additive) {
        for (size_t i = 0; i < 3; i++) {
          unsigned sum = dst[i] + div255(tinted[i] * sa);
          dst[i] = (uint8_t)(sum > 255u ? 255u : sum);
        }
        unsigned alpha = dst[3] + sa;
        dst[3] = (uint8_t)(alpha > 255u ? 255u : alpha);
      } else if (sa == 255u || dst[3] == 0) {
        memcpy(dst, tinted, sizeof tinted);
      } else {
        blend_pixel(dst, tinted);
      }
    }
  }
}

void tod_canvas_blit_rgba(tod_canvas *c, int32_t dst_x, int32_t dst_y,
                          const uint8_t *src_rgba, int32_t src_w, int32_t src_h,
                          size_t src_stride, bool additive,
                          uint8_t tint_r, uint8_t tint_g, uint8_t tint_b)
{
  const uint8_t tint[] = {tint_r, tint_g, tint_b};
  blit_rgba_scaled(c, dst_x, dst_y, src_rgba, src_w, src_h, src_stride, additive, 255u, tint, NULL, NULL);
}

void tod_canvas_blit_rgba_alpha(tod_canvas *c, int32_t dst_x, int32_t dst_y,
                                const uint8_t *src_rgba, int32_t src_w, int32_t src_h,
                                size_t src_stride, uint8_t alpha_scale,
                                uint8_t tint_r, uint8_t tint_g, uint8_t tint_b)
{
  const uint8_t tint[] = {tint_r, tint_g, tint_b};
  blit_rgba_scaled(c, dst_x, dst_y, src_rgba, src_w, src_h, src_stride, false, alpha_scale, tint, NULL, NULL);
}

static void blit_s8_scaled(tod_canvas *c, int32_t canvas_x, int32_t canvas_y,
                           const tod_s8_image *img, bool additive, uint8_t alpha_scale,
                           uint8_t tint_r, uint8_t tint_g, uint8_t tint_b)
{
  if (!img || !img->width || img->width > TOD_S8_MAX_DIM ||
      !img->height || img->height > TOD_S8_MAX_DIM)
    return;

  size_t stride = (size_t)img->width * 4u;
  if (img->rgba_size / stride < img->height)
    return;
  const uint8_t tint[] = {tint_r, tint_g, tint_b};
  blit_rgba_scaled(c, (int64_t)canvas_x + img->offset_x,
                   (int64_t)canvas_y + img->offset_y, img->rgba, (int32_t)img->width,
                   (int32_t)img->height, stride, additive, alpha_scale, tint,
                   img->row_min_x, img->row_max_x);
}

void tod_canvas_blit_s8(tod_canvas *c, int32_t canvas_x, int32_t canvas_y,
                        const tod_s8_image *img, bool additive,
                        uint8_t tint_r, uint8_t tint_g, uint8_t tint_b)
{
  blit_s8_scaled(c, canvas_x, canvas_y, img, additive, 255u, tint_r, tint_g, tint_b);
}

void tod_canvas_blit_s8_alpha(tod_canvas *c, int32_t canvas_x, int32_t canvas_y,
                              const tod_s8_image *img, uint8_t alpha_scale,
                              uint8_t tint_r, uint8_t tint_g, uint8_t tint_b)
{
  blit_s8_scaled(c, canvas_x, canvas_y, img, false, alpha_scale, tint_r, tint_g, tint_b);
}

void tod_canvas_blit_shadow(tod_canvas *c, int32_t foot_x, int32_t foot_y,
                            const tod_s8_image *img, int32_t sprite_x, int32_t sprite_y)
{
  (void)foot_x;
  if (!c || !c->rgba || !img || !img->rgba ||
      !img->width || img->width > TOD_S8_MAX_DIM ||
      !img->height || img->height > TOD_S8_MAX_DIM)
    return;
  size_t stride = (size_t)img->width * 4u;
  if (img->rgba_size / stride < img->height)
    return;

  enum { MASK_W = 512, MASK_H = 256 };
  uint8_t seen[(MASK_W * MASK_H) / 8];

  int64_t top_dy = (int64_t)foot_y - sprite_y;
  if (top_dy < -6)
    return;
  int64_t max_pos_dy = top_dy > 0 ? top_dy : 0;
  int64_t bx0 = (int64_t)sprite_x - (max_pos_dy * 7) / 10;
  int64_t by0 = (int64_t)foot_y - (max_pos_dy * 30) / 100;
  int64_t last_dy = top_dy - ((int64_t)img->height - 1);
  if (last_dy < -6)
    last_dy = -6;
  int64_t max_shear = last_dy >= 0 ? -(last_dy * 7) / 10 : (-last_dy * 7) / 10;
  int64_t max_y = last_dy >= 0 ? (int64_t)foot_y - (last_dy * 30) / 100
                               : (int64_t)foot_y + (-last_dy * 30) / 100;
  int64_t mw64 = (int64_t)sprite_x + (int64_t)img->width + max_shear - bx0;
  int64_t mh64 = max_y - by0 + 1;
  size_t mw = (size_t)(mw64 < MASK_W ? mw64 : MASK_W);
  size_t mh = (size_t)(mh64 < MASK_H ? mh64 : MASK_H);
  size_t mask_stride = (mw + 7u) / 8u;
  memset(seen, 0, mh * mask_stride);
  const uint8_t shadow_col[4] = {16, 6, 4, 128};

  for (int32_t sy = 0; sy < (int32_t)img->height; sy++) {
    int64_t py = (int64_t)sprite_y + sy;
    int64_t dy = (int64_t)foot_y - py;
    if (dy < -6)
      continue;
    int64_t sh_y = dy >= 0 ? (int64_t)foot_y - (dy * 30) / 100
                           : (int64_t)foot_y + ((-dy) * 30) / 100;
    if (sh_y < 0 || sh_y >= c->h)
      continue;
    int64_t shear_x = dy >= 0 ? -(dy * 7) / 10 : ((-dy) * 7) / 10;
    const uint8_t *row = img->rgba + (size_t)sy * stride;
    uint8_t *dst_row = c->rgba + (size_t)sh_y * c->stride;
    int64_t my = sh_y - by0;
    bool in_mask_y = my >= 0 && (uint64_t)my < mh;
    for (int32_t sx = 0; sx < (int32_t)img->width; sx++) {
      if (row[(size_t)sx * 4u + 3u] < 64u)
        continue;
      int64_t sh_x = (int64_t)sprite_x + sx + shear_x;
      if (sh_x < 0 || sh_x >= c->w)
        continue;
      if (in_mask_y) {
        int64_t mx = sh_x - bx0;
        if (mx >= 0 && (uint64_t)mx < mw) {
          size_t byte = (size_t)my * mask_stride + (size_t)mx / 8u;
          unsigned bit = (unsigned)mx & 7u;
          if (seen[byte] & (uint8_t)(1u << bit))
            continue;
          seen[byte] |= (uint8_t)(1u << bit);
        }
      }
      blend_pixel(dst_row + (size_t)sh_x * 4u, shadow_col);
    }
  }
}

/* Printable ASCII in order, leftmost pixel in bit 4. */
static const uint8_t builtin_rows[95][7] = {
  { 0, 0, 0, 0, 0, 0, 0}, /* space */
  { 4, 4, 4, 4, 4, 0, 4}, /* ! */
  {10,10,10, 0, 0, 0, 0}, /* " */
  {10,10,31,10,31,10,10}, /* # */
  { 4,15,20,14, 5,30, 4}, /* $ */
  {24,25, 2, 4, 8,19, 3}, /* % */
  {12,18,20, 8,21,18,13}, /* & */
  { 4, 4, 8, 0, 0, 0, 0}, /* ' */
  { 2, 4, 8, 8, 8, 4, 2}, /* ( */
  { 8, 4, 2, 2, 2, 4, 8}, /* ) */
  { 0, 4,21,14,21, 4, 0}, /* * */
  { 0, 4, 4,31, 4, 4, 0}, /* + */
  { 0, 0, 0, 0, 0, 4, 8}, /* , */
  { 0, 0, 0,31, 0, 0, 0}, /* - */
  { 0, 0, 0, 0, 0, 0, 4}, /* . */
  { 1, 1, 2, 4, 8,16,16}, /* / */
  {14,17,19,21,25,17,14}, /* 0 */
  { 4,12, 4, 4, 4, 4,14},
  {14,17, 1, 2, 4, 8,31},
  {30, 1, 1,14, 1, 1,30},
  { 2, 6,10,18,31, 2, 2},
  {31,16,16,30, 1, 1,30},
  { 6, 8,16,30,17,17,14},
  {31, 1, 2, 4, 8, 8, 8},
  {14,17,17,14,17,17,14},
  {14,17,17,15, 1, 2,12}, /* 9 */
  { 0, 0, 4, 0, 0, 4, 0}, /* : */
  { 0, 0, 4, 0, 0, 4, 8}, /* ; */
  { 1, 2, 4, 8, 4, 2, 1}, /* < */
  { 0, 0,31, 0,31, 0, 0}, /* = */
  {16, 8, 4, 2, 4, 8,16}, /* > */
  {14,17, 1, 2, 4, 0, 4}, /* ? */
  {14,17,23,21,23,16,14}, /* @ */
  {14,17,17,31,17,17,17}, /* A */
  {30,17,17,30,17,17,30},
  {14,17,16,16,16,17,14},
  {30,17,17,17,17,17,30},
  {31,16,16,30,16,16,31},
  {31,16,16,30,16,16,16},
  {14,17,16,23,17,17,15},
  {17,17,17,31,17,17,17},
  {14, 4, 4, 4, 4, 4,14},
  { 7, 2, 2, 2, 2,18,12},
  {17,18,20,24,20,18,17},
  {16,16,16,16,16,16,31},
  {17,27,21,21,17,17,17},
  {17,25,21,19,17,17,17},
  {14,17,17,17,17,17,14},
  {30,17,17,30,16,16,16},
  {14,17,17,17,21,18,13},
  {30,17,17,30,20,18,17},
  {15,16,16,14, 1, 1,30},
  {31, 4, 4, 4, 4, 4, 4},
  {17,17,17,17,17,17,14},
  {17,17,17,17,17,10, 4},
  {17,17,17,21,21,27,17},
  {17,17,10, 4,10,17,17},
  {17,17,10, 4, 4, 4, 4},
  {31, 1, 2, 4, 8,16,31}, /* Z */
  {14, 8, 8, 8, 8, 8,14}, /* [ */
  {16,16, 8, 4, 2, 1, 1}, /* backslash */
  {14, 2, 2, 2, 2, 2,14}, /* ] */
  { 4,10,17, 0, 0, 0, 0}, /* ^ */
  { 0, 0, 0, 0, 0, 0,31}, /* _ */
  { 8, 4, 0, 0, 0, 0, 0}, /* grave accent */
  { 0, 0,14, 1,15,17,15}, /* a */
  {16,16,22,25,17,17,30},
  { 0, 0,14,17,16,17,14},
  { 1, 1,13,19,17,17,15},
  { 0, 0,14,17,31,16,14},
  { 6, 9, 8,28, 8, 8, 8},
  { 0, 0,15,17,15, 1,14},
  {16,16,22,25,17,17,17},
  { 4, 0,12, 4, 4, 4,14},
  { 2, 0, 6, 2, 2,18,12},
  {16,16,18,20,24,20,18},
  {12, 4, 4, 4, 4, 4,14},
  { 0, 0,26,21,21,21,21},
  { 0, 0,22,25,17,17,17},
  { 0, 0,14,17,17,17,14},
  { 0, 0,30,17,30,16,16},
  { 0, 0,15,17,15, 1, 1},
  { 0, 0,22,25,16,16,16},
  { 0, 0,15,16,14, 1,30},
  { 8, 8,28, 8, 8, 9, 6},
  { 0, 0,17,17,17,19,13},
  { 0, 0,17,17,17,10, 4},
  { 0, 0,17,17,21,21,10},
  { 0, 0,17,10, 4,10,17},
  { 0, 0,17,17,15, 1,14},
  { 0, 0,31, 2, 4, 8,31}, /* z */
  { 2, 4, 4, 8, 4, 4, 2}, /* { */
  { 4, 4, 4, 4, 4, 4, 4}, /* | */
  { 8, 4, 4, 2, 4, 4, 8}, /* } */
  { 0, 0, 9,22, 0, 0, 0}, /* ~ */
};

int tod_font_init_builtin(tod_font *f)
{
  if (!f)
    return -1;

  tod_font font = {.glyph_w = 6, .glyph_h = 8};
  font.alpha = calloc(256u, 6u * 8u);
  if (!font.alpha)
    return -1;

  memset(font.advance, 6, sizeof font.advance);
  for (size_t i = 0; i < sizeof builtin_rows / sizeof builtin_rows[0]; i++) {
    uint8_t *glyph = font.alpha + (32u + i) * 6u * 8u;
    for (size_t y = 0; y < 7; y++)
      for (size_t x = 0; x < 5; x++)
        if (builtin_rows[i][y] & (16u >> x))
          glyph[y * 6u + x] = 255;
  }

  *f = font;
  return 0;
}

static int load_s8_font(tod_font *f, const tod_s8 *s8, const tod_vfs *vfs)
{
  uint16_t count = tod_s8_frame_count(s8);
  if (count < 128)
    return -1;

  tod_s8_frame_info info;
  unsigned w = 0, h = 0;
  for (uint16_t i = 32; i < count && i < 127; i++) {
    if (tod_s8_frame_info_get(s8, i, &info)) {
      if (info.canvas_width > w) w = info.canvas_width;
      if (info.canvas_height > h) h = info.canvas_height;
    }
  }

  if (!w || !h || w > 32 || h > 32)
    return -1;

  tod_s8_palette palette;
  if (!tod_s8_palette_get(s8, 0, &palette)) {
    tod_s8 *ps8 = NULL;
    bool pal_loaded = false;
    if (vfs && tod_s8_load_vfs(vfs, "Fonts/PAL_Grayscale.s8", &ps8) == TOD_S8_OK) {
      pal_loaded = tod_s8_palette_get(ps8, 0, &palette);
      tod_s8_free(ps8);
    }
    if (!pal_loaded) {
      for (unsigned p = 0; p < 256; p++) {
        uint16_t c = (uint16_t)((((p >> 3) & 0x1fu) << 11) |
                                (((p >> 2) & 0x3fu) << 5) |
                                ((p >> 3) & 0x1fu));
        palette.rgb565[p] = c;
      }
    }
  }

  unsigned space_adv = w / 3u;
  if (space_adv < 4u) space_adv = 4u;
  if (space_adv > 8u) space_adv = 8u;

  size_t cell_size = (size_t)w * h;
  tod_font font = {.glyph_w = (uint8_t)w, .glyph_h = (uint8_t)h};
  font.alpha = calloc(256u, cell_size);
  if (!font.alpha)
    return -1;

  memset(font.advance, (int)space_adv, sizeof font.advance);

  for (uint16_t i = 0; i < count && i < 256; i++) {
    tod_s8_image image = {0};
    if (tod_s8_decode_frame(s8, i, &palette, true, &image) != TOD_S8_OK) {
      tod_s8_image_free(&image);
      if (i >= 32 && i < 127) {
        tod_font_free(&font);
        return -1;
      }
      continue;
    }

    uint8_t *glyph = font.alpha + (size_t)i * cell_size;
    unsigned right = 0;
    unsigned min_x = image.width < w ? image.width : w;
    unsigned min_y = image.height < h ? image.height : h;

    for (unsigned y = 0; y < min_y; y++) {
      for (unsigned x = 0; x < min_x; x++) {
        size_t src_p = (size_t)y * image.width + x;
        uint8_t a = image.rgba[src_p * 4u + 3u];
        uint8_t lum = image.rgba[src_p * 4u + 0u];
        uint8_t cov = (uint8_t)(((unsigned)a * (unsigned)lum + 127u) / 255u);
        glyph[(size_t)y * w + x] = cov;
        if (cov > 16u) {
          if (x + 1u > right)
            right = x + 1u;
        }
      }
    }

    if (i != ' ') {
      if (right > 0) {
        unsigned adv = right + (right + 1u <= w ? 1u : 0u);
        if (adv < 3u) adv = 3u;
        if (adv > w) adv = w;
        font.advance[i] = (uint8_t)adv;
      }
    }

    tod_s8_image_free(&image);
  }

  font.advance[' '] = (uint8_t)space_adv;
  *f = font;
  return 0;
}

int tod_font_load_vfs(tod_font *f, const tod_vfs *vfs, const char *s8_path)
{
  if (!f)
    return -1;

  tod_s8 *s8 = NULL;
  if (vfs && s8_path && tod_s8_load_vfs(vfs, s8_path, &s8) == TOD_S8_OK) {
    int result = load_s8_font(f, s8, vfs);
    tod_s8_free(s8);
    if (result == 0)
      return 0;
  }
  return tod_font_init_builtin(f);
}

void tod_font_free(tod_font *f)
{
  if (f) {
    free(f->alpha);
    *f = (tod_font){0};
  }
}

int32_t tod_font_measure_text(const tod_font *f, const char *text, int scale)
{
  if (!f || !text)
    return 0;
  if (scale < 1)
    scale = 1;

  int64_t width = 0;
  int64_t max_width = 0;
  for (const unsigned char *p = (const unsigned char *)text; *p; p++) {
    if (*p == '\n') {
      width = 0;
    } else {
      width += (int64_t)f->advance[*p] * scale;
      if (width >= INT32_MAX)
        return INT32_MAX;
      if (width > max_width)
        max_width = width;
    }
  }
  return (int32_t)max_width;
}

static void draw_text_pass(tod_canvas *c, const tod_font *f, int64_t x,
                           int64_t y, const char *text, int scale,
                           const uint8_t color[4])
{
  int64_t pen_x = x;
  int64_t glyph_w = (int64_t)f->glyph_w * scale;
  int64_t glyph_h = (int64_t)f->glyph_h * scale;
  size_t cell_size = (size_t)f->glyph_w * f->glyph_h;
  for (const unsigned char *p = (const unsigned char *)text; *p && y < c->h; p++) {
    if (*p == '\n') {
      pen_x = x;
      y += glyph_h + 2;
      continue;
    }
    if (pen_x >= c->w)
      continue;

    if (pen_x + glyph_w > 0 && y + glyph_h > 0) {
      const uint8_t *glyph = f->alpha + *p * cell_size;
      for (unsigned gy = 0; gy < f->glyph_h; gy++) {
        for (unsigned gx = 0; gx < f->glyph_w; gx++) {
          uint8_t alpha = glyph[(size_t)gy * f->glyph_w + gx];
          if (alpha) {
            uint8_t ink[] = {color[0], color[1], color[2],
                             (uint8_t)((alpha * color[3] + 127u) / 255u)};
            fill_rect(c, pen_x + (int64_t)gx * scale, y + (int64_t)gy * scale,
                      scale, scale, ink);
          }
        }
      }
    }
    pen_x += (int64_t)f->advance[*p] * scale;
  }
}

void tod_font_draw_text(tod_canvas *c, const tod_font *f, int32_t x, int32_t y,
                        const char *text, uint8_t r, uint8_t g, uint8_t b,
                        uint8_t a, int scale, bool shadow)
{
  if (!c || !c->rgba || !f || !f->alpha || !text || !a)
    return;
  if (scale < 1)
    scale = 1;

  if (shadow) {
    const uint8_t black[] = {0, 0, 0, a};
    draw_text_pass(c, f, (int64_t)x + 1, (int64_t)y + 1, text, scale, black);
  }
  const uint8_t color[] = {r, g, b, a};
  draw_text_pass(c, f, x, y, text, scale, color);
}
