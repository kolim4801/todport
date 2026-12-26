/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "fmt/s8.h"

#include <stdlib.h>
#include <string.h>

struct tod_s8 {
  uint8_t *data;
  size_t len;
  tod_s8_rect bbox;
  uint16_t palette_count;
  uint16_t frame_count;
  uint16_t flags;
  uint32_t pal_data_start;
  uint32_t frame_table_offset;
};

typedef struct s8_hdr {
  tod_s8_rect bbox;
  uint16_t palette_count;
  uint16_t frame_count;
  uint16_t flags;
  uint32_t pal_tbl_off;
  uint32_t frame_tbl_off;
  uint32_t pal_data_start;
  uint32_t frame_data_start;
} s8_hdr;

static uint16_t rd16(const uint8_t *p)
{
  return (uint16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
}

static uint32_t rd32(const uint8_t *p)
{
  return (uint32_t)rd16(p) | ((uint32_t)rd16(p + 2u) << 16);
}

const char *tod_s8_status_str(tod_s8_status status)
{
  switch (status) {
  case TOD_S8_OK: return "ok";
  case TOD_S8_ERR_ARG: return "invalid argument";
  case TOD_S8_ERR_FORMAT: return "invalid s8 format";
  case TOD_S8_ERR_UNSUPPORTED_MODE: return "unsupported s8 mode";
  case TOD_S8_ERR_NO_PALETTE: return "missing s8 palette";
  case TOD_S8_ERR_LIMIT: return "s8 limit exceeded";
  case TOD_S8_ERR_NOMEM: return "out of memory";
  case TOD_S8_ERR_VFS: return "vfs error";
  default: return "unknown error";
  }
}

void tod_s8_rgb565_to_rgba(uint16_t rgb565, uint8_t alpha, uint8_t out_rgba[4])
{
  if (!out_rgba)
    return;

  unsigned r = (rgb565 >> 11) & 31u;
  unsigned g = (rgb565 >> 5) & 63u;
  unsigned b = rgb565 & 31u;

  out_rgba[0] = (uint8_t)((r << 3) | (r >> 2));
  out_rgba[1] = (uint8_t)((g << 2) | (g >> 4));
  out_rgba[2] = (uint8_t)((b << 3) | (b >> 2));
  out_rgba[3] = alpha;
}

uint8_t tod_s8_transparency_to_alpha(uint8_t transparency)
{
  if (transparency == 0)
    return 255u;
  if (transparency >= 32u)
    return 0;
  return (uint8_t)(((32u - transparency) * 255u + 16u) / 32u);
}

static tod_s8_rect read_rect(const uint8_t *p)
{
  return (tod_s8_rect){rd16(p), rd16(p + 2u), rd16(p + 4u), rd16(p + 6u)};
}

static tod_s8_status parse_file_header(const uint8_t *data, size_t len,
                                       bool require_full, s8_hdr *out)
{
  if (!data || len < 8u || memcmp(data, "SPR8v3.1", 8u) != 0)
    return TOD_S8_ERR_FORMAT;
  if (len < TOD_S8_HEADER_BYTES)
    return TOD_S8_ERR_FORMAT;
  if (len > TOD_S8_MAX_FILE_BYTES)
    return TOD_S8_ERR_LIMIT;

  uint32_t file_size = rd32(data + 8u);
  if (file_size < TOD_S8_HEADER_BYTES || (file_size & 1u) != 0u)
    return TOD_S8_ERR_FORMAT;
  if (file_size > TOD_S8_MAX_FILE_BYTES)
    return TOD_S8_ERR_LIMIT;
  if (require_full ? (file_size != len) : (len > file_size))
    return TOD_S8_ERR_FORMAT;

  tod_s8_rect bbox = read_rect(data + 12u);
  if (bbox.top > bbox.bottom || bbox.left > bbox.right)
    return TOD_S8_ERR_FORMAT;
  if (bbox.bottom > TOD_S8_MAX_DIM || bbox.right > TOD_S8_MAX_DIM)
    return TOD_S8_ERR_LIMIT;

  uint16_t pal_cnt = rd16(data + 20u);
  uint16_t frm_cnt = rd16(data + 22u);
  if (frm_cnt == 0)
    return TOD_S8_ERR_FORMAT;
  if (pal_cnt > TOD_S8_MAX_PALETTES || frm_cnt > TOD_S8_MAX_FRAMES)
    return TOD_S8_ERR_LIMIT;

  uint16_t flags = rd16(data + 24u);
  if ((flags & ~TOD_S8_FLAG_ALPHA_OP) != 0u)
    return TOD_S8_ERR_FORMAT;
  if ((rd16(data + 26u) | rd16(data + 28u) | rd16(data + 30u)) != 0u)
    return TOD_S8_ERR_FORMAT;

  uint32_t pal_tbl_off = rd32(data + 32u);
  uint32_t frm_tbl_off = rd32(data + 36u);
  if (frm_tbl_off != TOD_S8_HEADER_BYTES ||
      pal_tbl_off != (uint64_t)TOD_S8_HEADER_BYTES + (uint64_t)frm_cnt * 4u)
    return TOD_S8_ERR_FORMAT;

  uint64_t pal_data_start = (uint64_t)pal_tbl_off + (uint64_t)pal_cnt * 4u;
  uint64_t frame_data_start = pal_data_start + (uint64_t)pal_cnt * TOD_S8_PALETTE_BYTES;
  if (frame_data_start + (uint64_t)frm_cnt * 18u > file_size)
    return TOD_S8_ERR_FORMAT;

  *out = (s8_hdr){
    .bbox = bbox,
    .palette_count = pal_cnt,
    .frame_count = frm_cnt,
    .flags = flags,
    .pal_tbl_off = pal_tbl_off,
    .frame_tbl_off = frm_tbl_off,
    .pal_data_start = (uint32_t)pal_data_start,
    .frame_data_start = (uint32_t)frame_data_start,
  };
  return TOD_S8_OK;
}

bool tod_s8_probe_header(const uint8_t *data, size_t len)
{
  s8_hdr hdr;
  return parse_file_header(data, len, false, &hdr) == TOD_S8_OK;
}

static tod_s8_frame_info read_frame_info(const uint8_t *fh)
{
  return (tod_s8_frame_info){
    .canvas_width = rd16(fh),
    .canvas_height = rd16(fh + 2u),
    .rect = read_rect(fh + 4u),
    .palette_index = rd16(fh + 14u),
    .mode = (tod_s8_mode)fh[16],
  };
}

tod_s8_status tod_s8_open(const uint8_t *data, size_t len, tod_s8 **out_s8)
{
  if (out_s8)
    *out_s8 = NULL;
  if (!data || !out_s8)
    return TOD_S8_ERR_ARG;

  s8_hdr hdr;
  tod_s8_status status = parse_file_header(data, len, true, &hdr);
  if (status != TOD_S8_OK)
    return status;

  for (uint16_t p = 0; p < hdr.palette_count; ++p) {
    uint32_t offset = rd32(data + hdr.pal_tbl_off + (uint32_t)p * 4u);
    if (offset != hdr.pal_data_start + (uint32_t)p * TOD_S8_PALETTE_BYTES)
      return TOD_S8_ERR_FORMAT;
  }

  uint32_t prev_foff = 0;
  uint16_t max_cw = 0;
  uint16_t max_ch = 0;
  for (uint16_t f = 0; f < hdr.frame_count; ++f) {
    uint32_t foff = rd32(data + hdr.frame_tbl_off + (uint32_t)f * 4u);
    if ((foff & 1u) != 0u || (uint64_t)foff + 18u > len ||
        (f == 0 ? foff != hdr.frame_data_start
                : foff <= prev_foff || foff - prev_foff < 18u))
      return TOD_S8_ERR_FORMAT;

    const uint8_t *fh = data + foff;
    tod_s8_frame_info info = read_frame_info(fh);
    uint16_t cw = info.canvas_width;
    uint16_t ch = info.canvas_height;
    if (cw == 0 || ch == 0)
      return TOD_S8_ERR_FORMAT;
    if (cw > TOD_S8_MAX_DIM || ch > TOD_S8_MAX_DIM ||
        (uint32_t)cw * ch > TOD_S8_MAX_CANVAS_PIXELS)
      return TOD_S8_ERR_LIMIT;

    tod_s8_rect rect = info.rect;
    if (rect.top > rect.bottom || rect.bottom > ch ||
        rect.left > rect.right || rect.right > cw ||
        ((rect.top == rect.bottom) != (rect.left == rect.right)) ||
        rd16(fh + 12u) != 0)
      return TOD_S8_ERR_FORMAT;

    uint16_t pal_idx = info.palette_index;
    if (hdr.palette_count == 0 ? pal_idx != 0
                               : pal_idx == 0 || pal_idx > hdr.palette_count)
      return TOD_S8_ERR_FORMAT;

    if (info.mode != TOD_S8_MODE_RLE_ALPHA &&
        info.mode != TOD_S8_MODE_RLE_REPEAT &&
        info.mode != TOD_S8_MODE_ALPHA_SPANS)
      return TOD_S8_ERR_UNSUPPORTED_MODE;
    if ((hdr.flags & TOD_S8_FLAG_ALPHA_OP) && info.mode != TOD_S8_MODE_RLE_ALPHA)
      return TOD_S8_ERR_FORMAT;

    if (cw > max_cw)
      max_cw = cw;
    if (ch > max_ch)
      max_ch = ch;
    prev_foff = foff;
  }

  if (hdr.bbox.bottom > max_ch || hdr.bbox.right > max_cw)
    return TOD_S8_ERR_FORMAT;

  tod_s8 *s8 = malloc(sizeof(*s8));
  if (!s8)
    return TOD_S8_ERR_NOMEM;
  uint8_t *copy = malloc(len);
  if (!copy) {
    free(s8);
    return TOD_S8_ERR_NOMEM;
  }

  memcpy(copy, data, len);
  *s8 = (tod_s8){
    .data = copy,
    .len = len,
    .bbox = hdr.bbox,
    .palette_count = hdr.palette_count,
    .frame_count = hdr.frame_count,
    .flags = hdr.flags,
    .pal_data_start = hdr.pal_data_start,
    .frame_table_offset = hdr.frame_tbl_off,
  };
  *out_s8 = s8;
  return TOD_S8_OK;
}

tod_s8_status tod_s8_load_vfs(const tod_vfs *vfs, const char *path, tod_s8 **out_s8)
{
  if (!out_s8)
    return TOD_S8_ERR_ARG;
  *out_s8 = NULL;
  if (!vfs || !path || !*path)
    return TOD_S8_ERR_ARG;

  uint8_t *data = NULL;
  size_t len = 0;
  tod_vfs_status status = tod_vfs_read_all(vfs, path, TOD_S8_MAX_FILE_BYTES, &data, &len);
  switch (status) {
  case TOD_VFS_OK: break;
  case TOD_VFS_ERR_LIMIT: return TOD_S8_ERR_LIMIT;
  case TOD_VFS_ERR_NOMEM: return TOD_S8_ERR_NOMEM;
  default: return TOD_S8_ERR_VFS;
  }

  tod_s8_status s8_status = tod_s8_open(data, len, out_s8);
  free(data);
  return s8_status;
}

void tod_s8_free(tod_s8 *s8)
{
  if (s8) {
    free(s8->data);
    free(s8);
  }
}

uint16_t tod_s8_frame_count(const tod_s8 *s8)
{
  return s8 ? s8->frame_count : 0;
}

uint16_t tod_s8_palette_count(const tod_s8 *s8)
{
  return s8 ? s8->palette_count : 0;
}

uint16_t tod_s8_flags(const tod_s8 *s8)
{
  return s8 ? s8->flags : 0;
}

tod_s8_rect tod_s8_bbox(const tod_s8 *s8)
{
  return s8 ? s8->bbox : (tod_s8_rect){0};
}

bool tod_s8_palette_get(const tod_s8 *s8, uint16_t palette_index, tod_s8_palette *out_pal)
{
  if (!s8 || !out_pal || palette_index >= s8->palette_count)
    return false;

  const uint8_t *palette = s8->data + s8->pal_data_start +
                           (uint32_t)palette_index * TOD_S8_PALETTE_BYTES;
  for (size_t i = 0; i < TOD_S8_PALETTE_ENTRIES; ++i)
    out_pal->rgb565[i] = rd16(palette + i * 2u);
  return true;
}

bool tod_s8_frame_info_get(const tod_s8 *s8, uint16_t frame_index,
                           tod_s8_frame_info *out_info)
{
  if (!s8 || !out_info || frame_index >= s8->frame_count)
    return false;

  uint32_t frame_off = rd32(s8->data + s8->frame_table_offset + (uint32_t)frame_index * 4u);
  *out_info = read_frame_info(s8->data + frame_off);
  return true;
}

static inline void s8_emit_pixel(uint8_t *dst_rgba, uint32_t dst_stride,
                                 uint32_t x, uint32_t y, const tod_s8_palette *pal,
                                 uint8_t idx, uint8_t alpha)
{
  if (dst_rgba)
    tod_s8_rgb565_to_rgba(pal->rgb565[idx], alpha,
                          dst_rgba + (size_t)y * dst_stride + (size_t)x * 4u);
}

static tod_s8_status s8_decode_rle(const tod_s8 *s8, uint32_t frame_off,
                                  uint32_t frame_next, const tod_s8_frame_info *info,
                                  uint8_t *dst_rgba, uint32_t dst_stride,
                                  uint32_t off_x, uint32_t off_y,
                                  const tod_s8_palette *pal)
{
  uint32_t rw = info->rect.right - info->rect.left;
  uint32_t rh = info->rect.bottom - info->rect.top;
  uint32_t pos = frame_off + TOD_S8_FRAME_HEADER_BYTES;
  uint32_t x = 0;
  uint32_t y = 0;
  bool repeat_mode = info->mode == TOD_S8_MODE_RLE_REPEAT;

  if (rh == 0) {
    if (pos >= frame_next || s8->data[pos++] != 0x02u)
      return TOD_S8_ERR_FORMAT;
  }

  while (y < rh && pos < frame_next) {
    uint8_t op = s8->data[pos++];
    unsigned kind = op & 3u;
    uint32_t val = op >> 2;

    if (kind == 2u) {
      ++y;
      if (y < rh) {
        if (val > rw)
          return TOD_S8_ERR_FORMAT;
        x = val;
      } else if (val != 0) {
        return TOD_S8_ERR_FORMAT;
      }
      continue;
    }

    if (kind == 0u) {
      if (val == 0 || val > rw - x)
        return TOD_S8_ERR_FORMAT;
      x += val;
      continue;
    }

    if (kind == (repeat_mode ? 1u : 3u)) {
      uint32_t count = val + 1u;
      if (count > rw - x || count > frame_next - pos)
        return TOD_S8_ERR_FORMAT;
      if (dst_rgba) {
        for (uint32_t i = 0; i < count; ++i)
          s8_emit_pixel(dst_rgba, dst_stride, off_x + x++, off_y + y,
                        pal, s8->data[pos++], 255u);
      } else {
        pos += count;
        x += count;
      }
      continue;
    }

    uint32_t count = 1u;
    uint8_t alpha = 255u;
    if (repeat_mode) {
      count = val + 2u;
    } else {
      if (!(s8->flags & TOD_S8_FLAG_ALPHA_OP) || val == 0 || val >= 32u)
        return TOD_S8_ERR_FORMAT;
      alpha = tod_s8_transparency_to_alpha((uint8_t)val);
    }

    if (count > rw - x || pos >= frame_next)
      return TOD_S8_ERR_FORMAT;
    uint8_t idx = s8->data[pos++];
    if (dst_rgba) {
      for (uint32_t i = 0; i < count; ++i)
        s8_emit_pixel(dst_rgba, dst_stride, off_x + x++, off_y + y, pal, idx, alpha);
    } else {
      x += count;
    }
  }

  if (y != rh)
    return TOD_S8_ERR_FORMAT;
  if ((pos & 1u) != 0u) {
    if (pos >= frame_next || s8->data[pos++] != 0)
      return TOD_S8_ERR_FORMAT;
  }
  return pos == frame_next ? TOD_S8_OK : TOD_S8_ERR_FORMAT;
}

static tod_s8_status s8_decode_mode4(const tod_s8 *s8, uint32_t frame_off,
                                    uint32_t frame_next, const tod_s8_frame_info *info,
                                    uint8_t *dst_rgba, uint32_t dst_stride,
                                    uint32_t off_x, uint32_t off_y,
                                    const tod_s8_palette *pal)
{
  uint32_t rw = info->rect.right - info->rect.left;
  uint32_t rh = info->rect.bottom - info->rect.top;
  uint32_t header_end = frame_off + TOD_S8_FRAME_HEADER_BYTES;
  uint32_t rtbl = (header_end + 3u) & ~3u;
  if (rtbl > frame_next)
    return TOD_S8_ERR_FORMAT;
  for (uint32_t pos = header_end; pos < rtbl; ++pos) {
    if (s8->data[pos] != 0)
      return TOD_S8_ERR_FORMAT;
  }
  if (rh == 0)
    return rtbl == frame_next ? TOD_S8_OK : TOD_S8_ERR_FORMAT;

  uint64_t row_data_start64 = (uint64_t)rtbl + (uint64_t)rh * 4u;
  if (row_data_start64 > frame_next)
    return TOD_S8_ERR_FORMAT;
  uint32_t row_data_start = (uint32_t)row_data_start64;
  const uint8_t *row_table = s8->data + rtbl;
  uint32_t prev_roff = 0;
  for (uint32_t y = 0; y < rh; ++y) {
    uint32_t roff = rd32(row_table + y * 4u);
    if (roff == 0)
      continue;
    if ((roff & 1u) != 0u || roff < row_data_start ||
        (uint64_t)roff + 6u > frame_next ||
        (prev_roff == 0 ? roff != row_data_start : roff <= prev_roff))
      return TOD_S8_ERR_FORMAT;
    prev_roff = roff;
  }
  if (prev_roff == 0)
    return row_data_start == frame_next ? TOD_S8_OK : TOD_S8_ERR_FORMAT;

  for (uint32_t y = 0; y < rh; ++y) {
    uint32_t roff = rd32(row_table + y * 4u);
    if (roff == 0)
      continue;
    uint32_t row_next = frame_next;
    for (uint32_t next_y = y + 1u; next_y < rh; ++next_y) {
      uint32_t next_off = rd32(row_table + next_y * 4u);
      if (next_off != 0) {
        row_next = next_off;
        break;
      }
    }

    uint32_t hdr_pos = roff;
    uint32_t nspans = 0;
    uint32_t prev_x1 = 0;
    uint32_t payload_bytes = 0;
    bool last;
    do {
      if (hdr_pos + 4u > row_next || nspans >= rw)
        return TOD_S8_ERR_FORMAT;
      uint16_t w0 = rd16(s8->data + hdr_pos);
      uint16_t w1 = rd16(s8->data + hdr_pos + 2u);
      hdr_pos += 4u;
      ++nspans;

      bool opaque = (w0 & 0x8000u) != 0u;
      last = (w1 & 0x8000u) != 0u;
      uint32_t x0 = w0 & 0x7fffu;
      uint32_t x1 = w1 & 0x7fffu;
      if (x0 >= x1 || x1 > rw || x0 < prev_x1)
        return TOD_S8_ERR_FORMAT;
      prev_x1 = x1;
      uint32_t span_bytes = (x1 - x0) * (opaque ? 1u : 2u);
      if (span_bytes > row_next - roff - payload_bytes)
        return TOD_S8_ERR_FORMAT;
      payload_bytes += span_bytes;
    } while (!last);

    uint32_t pix_start = hdr_pos;
    if (payload_bytes > row_next - pix_start)
      return TOD_S8_ERR_FORMAT;
    uint32_t end_pos = pix_start + payload_bytes;
    if (end_pos + (end_pos & 1u) != row_next)
      return TOD_S8_ERR_FORMAT;

    uint32_t hpos = roff;
    uint32_t ppos = pix_start;
    for (uint32_t i = 0; i < nspans; ++i) {
      uint16_t w0 = rd16(s8->data + hpos);
      uint32_t x0 = w0 & 0x7fffu;
      uint32_t x1 = rd16(s8->data + hpos + 2u) & 0x7fffu;
      hpos += 4u;
      if ((w0 & 0x8000u) != 0u) {
        if (dst_rgba) {
          for (uint32_t x = x0; x < x1; ++x)
            s8_emit_pixel(dst_rgba, dst_stride, off_x + x, off_y + y,
                          pal, s8->data[ppos++], 255u);
        } else {
          ppos += x1 - x0;
        }
      } else {
        for (uint32_t x = x0; x < x1; ++x) {
          uint8_t t = s8->data[ppos++];
          uint8_t idx = s8->data[ppos++];
          if (t > 32u)
            return TOD_S8_ERR_FORMAT;
          if (t < 32u)
            s8_emit_pixel(dst_rgba, dst_stride, off_x + x, off_y + y,
                          pal, idx, tod_s8_transparency_to_alpha(t));
        }
      }
    }
  }
  return TOD_S8_OK;
}

static tod_s8_status s8_dispatch_frame(const tod_s8 *s8, uint16_t frame_index,
                                       uint8_t *dst_rgba, uint32_t dst_stride,
                                       uint32_t off_x, uint32_t off_y,
                                       const tod_s8_palette *pal)
{
  const uint8_t *entry = s8->data + s8->frame_table_offset + (uint32_t)frame_index * 4u;
  uint32_t frame_off = rd32(entry);
  uint32_t frame_next = frame_index + 1u < s8->frame_count
                        ? rd32(entry + 4u) : (uint32_t)s8->len;
  tod_s8_frame_info info = read_frame_info(s8->data + frame_off);
  if (info.mode == TOD_S8_MODE_ALPHA_SPANS)
    return s8_decode_mode4(s8, frame_off, frame_next, &info,
                           dst_rgba, dst_stride, off_x, off_y, pal);
  return s8_decode_rle(s8, frame_off, frame_next, &info,
                       dst_rgba, dst_stride, off_x, off_y, pal);
}

tod_s8_status tod_s8_validate_frame(const tod_s8 *s8, uint16_t frame_index)
{
  if (!s8 || frame_index >= s8->frame_count)
    return TOD_S8_ERR_ARG;
  return s8_dispatch_frame(s8, frame_index, NULL, 0, 0, 0, NULL);
}

tod_s8_status tod_s8_validate_all(const tod_s8 *s8)
{
  if (!s8)
    return TOD_S8_ERR_ARG;
  for (uint16_t i = 0; i < s8->frame_count; ++i) {
    tod_s8_status status = s8_dispatch_frame(s8, i, NULL, 0, 0, 0, NULL);
    if (status != TOD_S8_OK)
      return status;
  }
  return TOD_S8_OK;
}

tod_s8_status tod_s8_decode_frame(const tod_s8 *s8, uint16_t frame_index,
                                  const tod_s8_palette *palette_override, bool full_canvas,
                                  tod_s8_image *out_img)
{
  if (!s8 || !out_img || frame_index >= s8->frame_count)
    return TOD_S8_ERR_ARG;

  tod_s8_frame_info info = {0};
  tod_s8_frame_info_get(s8, frame_index, &info);
  tod_s8_palette embedded_palette;
  const tod_s8_palette *pal = palette_override;
  if (!pal) {
    if (info.palette_index == 0 ||
        !tod_s8_palette_get(s8, info.palette_index - 1u, &embedded_palette))
      return TOD_S8_ERR_NO_PALETTE;
    pal = &embedded_palette;
  }

  uint32_t rw = info.rect.right - info.rect.left;
  uint32_t rh = info.rect.bottom - info.rect.top;
  uint32_t out_w = full_canvas ? info.canvas_width : rw;
  uint32_t out_h = full_canvas ? info.canvas_height : rh;
  uint32_t draw_x = full_canvas ? info.rect.left : 0u;
  uint32_t draw_y = full_canvas ? info.rect.top : 0u;
  if (out_w > 0 && out_h > TOD_S8_MAX_CANVAS_PIXELS / out_w)
    return TOD_S8_ERR_LIMIT;

  tod_s8_status status = s8_dispatch_frame(s8, frame_index, NULL, 0, 0, 0, NULL);
  if (status != TOD_S8_OK)
    return status;

  uint8_t *rgba = NULL;
  size_t pixels = (size_t)out_w * out_h;
  if (pixels > 0) {
    rgba = calloc(pixels, 4u);
    if (!rgba)
      return TOD_S8_ERR_NOMEM;
    status = s8_dispatch_frame(s8, frame_index, rgba, out_w * 4u, draw_x, draw_y, pal);
    if (status != TOD_S8_OK) {
      free(rgba);
      return status;
    }
  }

  uint16_t *row_min_x = NULL;
  if (out_h) {
    row_min_x = malloc((size_t)out_h * 2u * sizeof(*row_min_x));
    if (!row_min_x) {
      free(rgba);
      return TOD_S8_ERR_NOMEM;
    }
    uint16_t *row_max_x = row_min_x + out_h;
    for (uint32_t y = 0; y < out_h; ++y) {
      uint32_t first = out_w, last = 0;
      for (uint32_t x = 0; x < out_w; ++x) {
        if (rgba[((size_t)y * out_w + x) * 4u + 3u]) {
          if (first == out_w) first = x;
          last = x + 1u;
        }
      }
      row_min_x[y] = (uint16_t)first;
      row_max_x[y] = (uint16_t)last;
    }
  }

  *out_img = (tod_s8_image){
    .width = out_w,
    .height = out_h,
    .canvas_width = info.canvas_width,
    .canvas_height = info.canvas_height,
    .offset_x = full_canvas ? 0u : info.rect.left,
    .offset_y = full_canvas ? 0u : info.rect.top,
    .rgba = rgba,
    .rgba_size = pixels * 4u,
    .row_min_x = row_min_x,
    .row_max_x = row_min_x ? row_min_x + out_h : NULL,
  };
  return TOD_S8_OK;
}

void tod_s8_image_free(tod_s8_image *img)
{
  if (img) {
    free(img->rgba);
    free(img->row_min_x);
    *img = (tod_s8_image){0};
  }
}
