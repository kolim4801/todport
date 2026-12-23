/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "fmt/fmt.h"
#include "fmt/xml_bin.h"
#include "fmt/s8.h"
#include "vfs/lot.h"
#include "vfs/vfs_hash.h"

#include <stdlib.h>
#include <string.h>

const char *tod_fmt_component(void)
{
  return "fmt";
}

static bool ascii_space(uint8_t ch)
{
  return ch == ' ' || (ch >= '\t' && ch <= '\r');
}

static const uint8_t *skip_space(const uint8_t *p, const uint8_t *end)
{
  while (p != end && ascii_space(*p))
    ++p;
  return p;
}

static const uint8_t *line_end(const uint8_t *p, const uint8_t *end)
{
  while (p != end && *p != '\n' && *p != '\r')
    ++p;
  return p;
}

static bool xml_space(uint8_t ch)
{
  return ch == ' ' || ch == '\t' || ch == '\r' || ch == '\n';
}

static unsigned ascii_lower(unsigned ch)
{
  return ch >= 'A' && ch <= 'Z' ? ch + ('a' - 'A') : ch;
}

static bool ascii_prefix_ci(const uint8_t *p, size_t len, const char *prefix)
{
  for (; *prefix; ++prefix, ++p, --len) {
    if (len == 0 || ascii_lower(*p) != (unsigned char)*prefix)
      return false;
  }
  return true;
}

static bool printable_text(const uint8_t *p, size_t len, bool *has_non_xml_space,
                           bool *has_del_or_c1)
{
  *has_non_xml_space = false;
  *has_del_or_c1 = false;
  while (len != 0) {
    uint8_t lead = *p++;
    --len;
    if (lead < 0x80) {
      if (lead < 0x20 && !ascii_space(lead))
        return false;
      if (lead == '\v' || lead == '\f')
        *has_non_xml_space = true;
      if (lead == 0x7f)
        *has_del_or_c1 = true;
      continue;
    }

    unsigned tail;
    uint32_t codepoint;
    uint32_t minimum;
    if (lead >= 0xc2 && lead <= 0xdf) {
      tail = 1;
      codepoint = lead & 0x1f;
      minimum = 0x80;
    } else if (lead >= 0xe0 && lead <= 0xef) {
      tail = 2;
      codepoint = lead & 0x0f;
      minimum = 0x800;
    } else if (lead >= 0xf0 && lead <= 0xf4) {
      tail = 3;
      codepoint = lead & 0x07;
      minimum = 0x10000;
    } else {
      return false;
    }

    if (len < tail)
      return false;
    len -= tail;
    while (tail-- != 0) {
      uint8_t byte = *p++;
      if ((byte & 0xc0) != 0x80)
        return false;
      codepoint = (codepoint << 6) | (byte & 0x3f);
    }
    if (codepoint < minimum || codepoint > 0x10ffff ||
        (codepoint >= 0xd800 && codepoint <= 0xdfff) ||
        codepoint == 0xfffe || codepoint == 0xffff)
      return false;
    if (codepoint >= 0x80 && codepoint <= 0x9f)
      *has_del_or_c1 = true;
  }
  return true;
}

static const uint8_t *skip_doctype(const uint8_t *p, const uint8_t *end)
{
  if (end - p < 10 || memcmp(p, "<!DOCTYPE", 9) != 0 || !ascii_space(p[9]))
    return NULL;

  p += 10;
  size_t subset_depth = 0;
  while (p < end) {
    if (subset_depth > 0 && end - p >= 4 && memcmp(p, "<!--", 4) == 0) {
      p += 4;
      while (end - p >= 3 && memcmp(p, "-->", 3) != 0)
        ++p;
      if (end - p < 3)
        return NULL;
      p += 3;
      continue;
    }
    if (subset_depth > 0 && end - p >= 2 && p[0] == '<' && p[1] == '?') {
      p += 2;
      while (end - p >= 2 && memcmp(p, "?>", 2) != 0)
        ++p;
      if (end - p < 2)
        return NULL;
      p += 2;
      continue;
    }
    if (*p == '"' || *p == '\'') {
      uint8_t quote = *p++;
      while (p < end && *p != quote)
        ++p;
      if (p == end)
        return NULL;
      ++p;
      continue;
    }
    if (*p == '[') {
      ++subset_depth;
      ++p;
      continue;
    }
    if (*p == ']') {
      if (subset_depth > 0)
        --subset_depth;
      ++p;
      continue;
    }
    if (subset_depth == 0 && *p == '>')
      return p + 1;
    ++p;
  }
  return NULL;
}

static bool xml_name_start(uint8_t ch)
{
  return (ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z') ||
         ch == '_' || ch == ':' || ch >= 0x80;
}

static bool xml_start(const uint8_t *p, const uint8_t *end, bool allow_xml_decl)
{
  for (;;) {
    p = skip_space(p, end);
    if (end - p >= 5 && memcmp(p, "<?xml", 5) == 0 &&
        (end - p == 5 || ascii_space(p[5]) || p[5] == '?')) {
      if (!allow_xml_decl)
        return false;
      p += 5;
      while (end - p >= 2 && memcmp(p, "?>", 2) != 0)
        ++p;
      if (end - p < 2)
        return true;
      p = skip_space(p + 2, end);
      if (p == end)
        return true;
      allow_xml_decl = false;
      continue;
    }
    if (end - p >= 3 && p[0] == '<' && p[1] == '?' &&
        xml_name_start(p[2])) {
      p += 3;
      while (end - p >= 2 && memcmp(p, "?>", 2) != 0)
        ++p;
      if (end - p < 2)
        return false;
      p += 2;
      continue;
    }
    if (end - p >= 4 && memcmp(p, "<!--", 4) == 0) {
      p += 4;
      while (end - p >= 3 && memcmp(p, "-->", 3) != 0)
        ++p;
      if (end - p < 3)
        return false;
      p += 3;
      continue;
    }
    if (end - p >= 9 && memcmp(p, "<!DOCTYPE", 9) == 0) {
      p = skip_doctype(p, end);
      if (!p)
        return false;
      continue;
    }
    break;
  }

  return end - p >= 2 && p[0] == '<' && xml_name_start(p[1]);
}

static bool xml_single_byte_encoding(const uint8_t *p, size_t len)
{
  if (ascii_prefix_ci(p, len, "iso-8859-") ||
      ascii_prefix_ci(p, len, "iso_8859-")) {
    p += 9;
    len -= 9;
    return (len == 1 && p[0] >= '1' && p[0] <= '9') ||
           (len == 2 && p[0] == '1' && p[1] >= '0' && p[1] <= '6' &&
            p[1] != '2');
  }
  return (ascii_prefix_ci(p, len, "latin") &&
          ((len == 6 && p[5] >= '1' && p[5] <= '9') ||
           (len == 7 && memcmp(p + 5, "10", 2) == 0))) ||
         (len == 12 && ascii_prefix_ci(p, len, "windows-125") &&
          p[11] >= '0' && p[11] <= '8') ||
         (len == 6 && ascii_prefix_ci(p, len, "cp125") &&
          p[5] >= '0' && p[5] <= '8');
}

static const uint8_t *xml_skip_space(const uint8_t *p, const uint8_t *end)
{
  while (p != end && xml_space(*p))
    ++p;
  return p;
}

static bool probe_declared_single_byte_xml(const uint8_t *data, size_t len)
{
  if (len < 7 || memcmp(data, "<?xml", 5) != 0 || !xml_space(data[5]))
    return false;

  const uint8_t *end = data + len;
  const uint8_t *decl_end = data + 5;
  while (end - decl_end >= 2 && memcmp(decl_end, "?>", 2) != 0) {
    if (!xml_space(*decl_end) && (*decl_end < 0x20 || *decl_end > 0x7e))
      return false;
    ++decl_end;
  }
  if (end - decl_end < 2)
    return false;

  static const char *const names[] = {"version", "encoding", "standalone"};
  unsigned next = 0;
  bool single_byte = false;
  const uint8_t *p = xml_skip_space(data + 5, decl_end);
  while (p != decl_end) {
    unsigned attr = next;
    while (attr < 3) {
      size_t name_len = strlen(names[attr]);
      if ((size_t)(decl_end - p) >= name_len &&
          memcmp(p, names[attr], name_len) == 0) {
        p = xml_skip_space(p + name_len, decl_end);
        break;
      }
      if (attr == 0)
        return false;
      ++attr;
    }
    if (attr == 3 || p == decl_end || *p != '=')
      return false;
    p = xml_skip_space(p + 1, decl_end);
    if (p == decl_end || (*p != '"' && *p != '\''))
      return false;
    const uint8_t *value = p + 1;
    const uint8_t *quote = memchr(value, *p, (size_t)(decl_end - value));
    if (!quote)
      return false;
    size_t value_len = (size_t)(quote - value);
    if (attr == 0 && (value_len != 3 || memcmp(value, "1.", 2) != 0 ||
                      (value[2] != '0' && value[2] != '1')))
      return false;
    if (attr == 1)
      single_byte = xml_single_byte_encoding(value, value_len);
    if (attr == 2 && !((value_len == 3 && memcmp(value, "yes", 3) == 0) ||
                       (value_len == 2 && memcmp(value, "no", 2) == 0)))
      return false;
    next = attr + 1;
    p = quote + 1;
    if (p != decl_end && !xml_space(*p))
      return false;
    p = xml_skip_space(p, decl_end);
  }
  if (!single_byte)
    return false;

  const uint8_t *after_decl = decl_end + 2;
  for (p = after_decl; p != end; ++p) {
    if (*p < 0x20 && !xml_space(*p))
      return false;
  }
  return xml_start(after_decl, end, false);
}

static uint32_t utf16_unit(const uint8_t *p, bool little_endian)
{
  return little_endian ? ((uint32_t)p[1] << 8) | p[0]
                       : ((uint32_t)p[0] << 8) | p[1];
}

static uint32_t utf16_scalar(const uint8_t **p, const uint8_t *end,
                             bool little_endian)
{
  uint32_t first = utf16_unit(*p, little_endian);
  *p += 2;
  if (first < 0xd800u || first > 0xdfffu)
    return first;
  if (first > 0xdbffu || *p == end)
    return 0;

  uint32_t second = utf16_unit(*p, little_endian);
  if (second < 0xdc00u || second > 0xdfffu)
    return 0;
  *p += 2;
  return 0x10000u + ((first - 0xd800u) << 10) + (second - 0xdc00u);
}

static bool utf16_is_space(uint32_t u)
{
  return u == ' ' || u == '\t' || u == '\r' || u == '\n';
}

static const uint8_t *utf16_skip_space(const uint8_t *p, const uint8_t *end,
                                       bool le)
{
  while (p != end && utf16_is_space(utf16_unit(p, le)))
    p += 2;
  return p;
}

static bool utf16_match_ascii(const uint8_t *p, const uint8_t *end, bool le,
                              const char *lit, size_t n)
{
  if ((size_t)(end - p) / 2u < n)
    return false;
  for (size_t i = 0; i < n; ++i, p += 2) {
    if (utf16_unit(p, le) != (uint8_t)lit[i])
      return false;
  }
  return true;
}

static bool utf16_xml_name_start(uint32_t u)
{
  return (u >= 'A' && u <= 'Z') || (u >= 'a' && u <= 'z') ||
         u == '_' || u == ':' || u >= 0x80u;
}

static const uint8_t *utf16_skip_doctype(const uint8_t *p, const uint8_t *end,
                                         bool le)
{
  if (end - p < 20 || !utf16_match_ascii(p, end, le, "<!DOCTYPE", 9) ||
      !utf16_is_space(utf16_unit(p + 18, le)))
    return NULL;

  p += 20;
  size_t subset_depth = 0;
  while (p != end) {
    if (subset_depth > 0 && utf16_match_ascii(p, end, le, "<!--", 4)) {
      p += 8;
      while (end - p >= 6 && !utf16_match_ascii(p, end, le, "-->", 3))
        p += 2;
      if (end - p < 6)
        return NULL;
      p += 6;
      continue;
    }
    if (subset_depth > 0 && utf16_match_ascii(p, end, le, "<?", 2)) {
      p += 4;
      while (end - p >= 4 && !utf16_match_ascii(p, end, le, "?>", 2))
        p += 2;
      if (end - p < 4)
        return NULL;
      p += 4;
      continue;
    }

    uint32_t u = utf16_unit(p, le);
    if (u == '"' || u == '\'') {
      p += 2;
      while (p != end && utf16_unit(p, le) != u)
        p += 2;
      if (p == end)
        return NULL;
    } else if (u == '[') {
      ++subset_depth;
    } else if (u == ']') {
      if (subset_depth > 0)
        --subset_depth;
    } else if (subset_depth == 0 && u == '>') {
      return p + 2;
    }
    p += 2;
  }
  return NULL;
}

static bool utf16_xml_start(const uint8_t *p, const uint8_t *end, bool le)
{
  bool allow_xml_decl = true;
  for (;;) {
    p = utf16_skip_space(p, end, le);
    if (utf16_match_ascii(p, end, le, "<?xml", 5) &&
        (end - p == 10 || utf16_is_space(utf16_unit(p + 10, le)) ||
         utf16_unit(p + 10, le) == '?')) {
      if (!allow_xml_decl)
        return false;
      p += 10;
      while (end - p >= 4 && !utf16_match_ascii(p, end, le, "?>", 2))
        p += 2;
      if (end - p < 4)
        return true;
      p = utf16_skip_space(p + 4, end, le);
      if (p == end)
        return true;
      allow_xml_decl = false;
      continue;
    }
    if (end - p >= 6 && utf16_match_ascii(p, end, le, "<?", 2) &&
        utf16_xml_name_start(utf16_unit(p + 4, le))) {
      p += 6;
      while (end - p >= 4 && !utf16_match_ascii(p, end, le, "?>", 2))
        p += 2;
      if (end - p < 4)
        return false;
      p += 4;
      continue;
    }
    if (utf16_match_ascii(p, end, le, "<!--", 4)) {
      p += 8;
      while (end - p >= 6 && !utf16_match_ascii(p, end, le, "-->", 3))
        p += 2;
      if (end - p < 6)
        return false;
      p += 6;
      continue;
    }
    if (utf16_match_ascii(p, end, le, "<!DOCTYPE", 9)) {
      p = utf16_skip_doctype(p, end, le);
      if (!p)
        return false;
      continue;
    }
    break;
  }

  return end - p >= 4 && utf16_unit(p, le) == '<' &&
         utf16_xml_name_start(utf16_unit(p + 2, le));
}

static tod_fmt_kind probe_utf16_xml(const uint8_t *start, const uint8_t *end,
                                    bool little_endian)
{
  bool starts_xml = false;
  for (const uint8_t *p = start; p != end;) {
    uint32_t scalar = utf16_scalar(&p, end, little_endian);
    bool space = utf16_is_space(scalar);
    if ((scalar < 0x20u && !space) ||
        scalar == 0xfffeu || scalar == 0xffffu)
      return TOD_FMT_UNKNOWN;
    if (!starts_xml && !space) {
      if (scalar != '<')
        return TOD_FMT_UNKNOWN;
      starts_xml = true;
    }
  }
  if (!starts_xml)
    return TOD_FMT_UNKNOWN;

  return utf16_xml_start(start, end, little_endian) ? TOD_FMT_XML : TOD_FMT_UNKNOWN;
}

static bool is_mp3_frame_header(const uint8_t *p, size_t len)
{
  return len >= 4 && p[0] == 0xff && (p[1] & 0xe0) == 0xe0 &&
         ((p[1] >> 3) & 3) != 1 && ((p[1] >> 1) & 3) == 1 &&
         ((p[2] >> 4) & 0xf) != 0xf && ((p[2] >> 2) & 3) != 3 &&
         (p[3] & 0x03u) != 0x02u;
}

static bool is_id3v2_mp3(const uint8_t *p, size_t len)
{
  if (len < 10 || memcmp(p, "ID3", 3) != 0 ||
      p[3] < 2 || p[3] > 4 || p[4] == 0xff ||
      ((p[6] | p[7] | p[8] | p[9]) & 0x80u) != 0)
    return false;

  uint8_t reserved_mask = p[3] == 2 ? 0x3fu : (p[3] == 3 ? 0x1fu : 0x0fu);
  if ((p[5] & reserved_mask) != 0)
    return false;

  _Static_assert(SIZE_MAX >= 0x0fffffffu + 20u, "ID3v2 tag must fit in size_t");
  size_t tag_size = ((size_t)p[6] << 21) | ((size_t)p[7] << 14) |
                    ((size_t)p[8] << 7) | p[9];
  size_t total = 10u + tag_size;
  if (p[3] == 4 && (p[5] & 0x10u) != 0) {
    if (total + 10u > len ||
        memcmp(p + total, "3DI", 3) != 0 ||
        memcmp(p + total + 3u, p + 3u, 7u) != 0)
      return false;
    total += 10u;
  }
  return total < len && is_mp3_frame_header(p + total, len - total);
}

static bool cfg_parse_body(const uint8_t *p, const uint8_t *end, tod_fmt_cfg *parsed);

tod_fmt_kind tod_fmt_probe(const void *data, size_t len)
{
  const uint8_t *p = data;
  if (!p || len == 0)
    return TOD_FMT_UNKNOWN;
  if (len >= 8 && memcmp(p, "SPR8v3.1", 8) == 0 &&
      (len < TOD_S8_HEADER_BYTES || tod_s8_probe_header(p, len)))
    return TOD_FMT_SPR8_V31;
  if (len >= 12 && memcmp(p, "RIFF", 4) == 0 && memcmp(p + 8, "WAVE", 4) == 0)
    return TOD_FMT_WAV;
  if (len >= 4 && memcmp(p, "BIK", 3) == 0 &&
      (p[3] == 'b' || p[3] == 'd' || p[3] == 'f' || p[3] == 'g' ||
       p[3] == 'h' || p[3] == 'i' || p[3] == 'k'))
    return TOD_FMT_BINK;
  if (is_mp3_frame_header(p, len) || is_id3v2_mp3(p, len))
    return TOD_FMT_MP3;
  if (len >= 8u && len <= TOD_XML_BIN_MAX_WIRE_BYTES) {
    bool u16 = len >= 12u && p[0] == 0u && p[1] == 0u &&
               p[2] == 0u && p[3] == 0u;
    const uint8_t *stream_src = u16 ? p + 4u : p;
    size_t stream_len = u16 ? len - 4u : len;
    if (tod_lot_probe_block_stream(stream_src, stream_len, u16 ? 13u : 12u,
                                   TOD_XML_BIN_MAX_DECOMP_BYTES, NULL) &&
        tod_xml_bin_validate(p, len, NULL) == TOD_XML_BIN_OK)
      return TOD_FMT_XML_BIN;
  }
  if (len >= 4 && len % 2u == 0) {
    if ((p[0] == 0xff && p[1] == 0xfe) || (p[0] == 0xfe && p[1] == 0xff))
      return probe_utf16_xml(p + 2, p + len, p[0] == 0xff);
    if (p[1] == 0x00 && (p[0] == '<' || p[0] == ' ' || p[0] == '\t' ||
                         p[0] == '\r' || p[0] == '\n'))
      return probe_utf16_xml(p, p + len, true);
    if (p[0] == 0x00 && (p[1] == '<' || p[1] == ' ' || p[1] == '\t' ||
                         p[1] == '\r' || p[1] == '\n'))
      return probe_utf16_xml(p, p + len, false);
  }
  if (probe_declared_single_byte_xml(p, len))
    return TOD_FMT_XML;
  bool has_non_xml_space, has_del_or_c1;
  if (!printable_text(p, len, &has_non_xml_space, &has_del_or_c1))
    return TOD_FMT_UNKNOWN;

  const uint8_t *end = p + len;
  if (end - p >= 3 && p[0] == 0xef && p[1] == 0xbb && p[2] == 0xbf)
    p += 3;
  p = skip_space(p, end);
  if (!has_non_xml_space && xml_start(p, end, true))
    return TOD_FMT_XML;
  if (has_non_xml_space || has_del_or_c1)
    return TOD_FMT_UNKNOWN;
  if (len > TOD_FMT_CFG_MAX_FILE_BYTES)
    return TOD_FMT_UNKNOWN;
  tod_fmt_cfg parsed;
  tod_fmt_cfg_init(&parsed);
  bool is_cfg = cfg_parse_body(p, end, &parsed);
  tod_fmt_cfg_free(&parsed);
  return is_cfg ? TOD_FMT_SETA_CFG : TOD_FMT_UNKNOWN;
}

const char *tod_fmt_kind_name(tod_fmt_kind kind)
{
  switch (kind) {
  case TOD_FMT_SPR8_V31: return "SPR8v3.1";
  case TOD_FMT_WAV: return "WAV";
  case TOD_FMT_BINK: return "Bink";
  case TOD_FMT_MP3: return "MP3";
  case TOD_FMT_XML_BIN: return "XML.BIN";
  case TOD_FMT_XML: return "XML";
  case TOD_FMT_SETA_CFG: return "seta CFG";
  default: return "unknown";
  }
}

void tod_fmt_cfg_init(tod_fmt_cfg *cfg)
{
  if (cfg)
    *cfg = (tod_fmt_cfg){0};
}

void tod_fmt_cfg_free(tod_fmt_cfg *cfg)
{
  if (cfg) {
    free(cfg->entries);
    free(cfg->slots);
    tod_fmt_cfg_init(cfg);
  }
}

#define TOD_FMT_CFG_SLOTS 1024u
_Static_assert(TOD_FMT_CFG_SLOTS >= TOD_FMT_CFG_MAX_ENTRIES * 2u &&
               (TOD_FMT_CFG_SLOTS & (TOD_FMT_CFG_SLOTS - 1u)) == 0 &&
               TOD_FMT_CFG_MAX_ENTRIES < UINT16_MAX, "CFG hash table bounds");

static bool cfg_key_equal(const char *a, const char *b)
{
  while (*a && ascii_lower((unsigned char)*a) == ascii_lower((unsigned char)*b)) {
    ++a;
    ++b;
  }
  return ascii_lower((unsigned char)*a) == ascii_lower((unsigned char)*b);
}

static uint64_t cfg_hash_key(const tod_fmt_cfg *cfg, const char *key)
{
  tod_vfs_hash_ctx ctx;
  tod_vfs_hash_init(&ctx, &(tod_vfs_hash_key){cfg->hash_k0, cfg->hash_k1});
  for (const unsigned char *p = (const unsigned char *)key; *p; ++p) {
    uint64_t byte = (uint8_t)ascii_lower(*p);
    ctx.block |= byte << ((ctx.len & 7u) * 8u);
    ++ctx.len;
    if ((ctx.len & 7u) == 0) {
      ctx.v3 ^= ctx.block;
      tod_vfs_sip_round(&ctx.v0, &ctx.v1, &ctx.v2, &ctx.v3);
      tod_vfs_sip_round(&ctx.v0, &ctx.v1, &ctx.v2, &ctx.v3);
      ctx.v0 ^= ctx.block;
      ctx.block = 0;
    }
  }
  return tod_vfs_hash_finish(&ctx);
}

static size_t cfg_find_slot(const tod_fmt_cfg *cfg, const char *key)
{
  size_t mask = cfg->slot_count - 1u;
  size_t slot = (size_t)cfg_hash_key(cfg, key) & mask;
  while (cfg->slots[slot] != 0 &&
         !cfg_key_equal(cfg->entries[cfg->slots[slot] - 1u].key, key))
    slot = (slot + 1u) & mask;
  return slot;
}

const char *tod_fmt_cfg_get(const tod_fmt_cfg *cfg, const char *key)
{
  if (!cfg || !key || !cfg->slots || !cfg->slot_count || !cfg->hash_ready)
    return NULL;
  uint16_t id = cfg->slots[cfg_find_slot(cfg, key)];
  return id ? cfg->entries[id - 1u].value : NULL;
}

static bool cfg_set(tod_fmt_cfg *cfg, const tod_fmt_cfg_entry *entry)
{
  if (!cfg->slots) {
    tod_vfs_hash_key hkey;
    if (!tod_vfs_hash_key_init(&hkey))
      return false;
    cfg->slots = calloc(TOD_FMT_CFG_SLOTS, sizeof(*cfg->slots));
    if (!cfg->slots)
      return false;
    cfg->slot_count = TOD_FMT_CFG_SLOTS;
    cfg->hash_k0 = hkey.k0;
    cfg->hash_k1 = hkey.k1;
    cfg->hash_ready = true;
  }

  size_t slot = cfg_find_slot(cfg, entry->key);
  if (cfg->slots[slot] != 0) {
    memcpy(cfg->entries[cfg->slots[slot] - 1u].value, entry->value, sizeof(entry->value));
    return true;
  }

  if (cfg->count == cfg->capacity) {
    if (cfg->capacity == TOD_FMT_CFG_MAX_ENTRIES)
      return false;
    size_t capacity = cfg->capacity ? cfg->capacity * 2 : 16;
    if (capacity > TOD_FMT_CFG_MAX_ENTRIES)
      capacity = TOD_FMT_CFG_MAX_ENTRIES;
    tod_fmt_cfg_entry *entries = realloc(cfg->entries, capacity * sizeof(*entries));
    if (!entries)
      return false;
    cfg->entries = entries;
    cfg->capacity = capacity;
  }
  cfg->entries[cfg->count++] = *entry;
  cfg->slots[slot] = (uint16_t)cfg->count;
  return true;
}

static bool cfg_is_comment(const uint8_t *p, const uint8_t *end)
{
  return *p == '#' || *p == ';' ||
         (end - p >= 2 && p[0] == '/' && p[1] == '/');
}

static bool cfg_match_kw(const uint8_t *p, const uint8_t *end, const char *kw)
{
  size_t len = strlen(kw);
  return (size_t)(end - p) > len && ascii_space(p[len]) &&
         ascii_prefix_ci(p, len, kw);
}

static bool cfg_parse_token(const uint8_t **cursor, const uint8_t *end,
                            const uint8_t **token, size_t *len)
{
  const uint8_t *p = skip_space(*cursor, end);
  if (p == end || cfg_is_comment(p, end))
    return false;

  *token = p;
  if (*p == '"') {
    *token = ++p;
    const uint8_t *quote = memchr(p, '"', (size_t)(end - p));
    if (!quote || (quote + 1 != end && !ascii_space(quote[1]) &&
                   !cfg_is_comment(quote + 1, end)))
      return false;
    *len = (size_t)(quote - p);
    *cursor = quote + 1;
  } else {
    while (p != end && !ascii_space(*p) && !cfg_is_comment(p, end)) {
      if (*p == '"')
        return false;
      ++p;
    }
    *len = (size_t)(p - *token);
    *cursor = p;
  }
  return true;
}

static bool cfg_trailing_ok(const uint8_t *p, const uint8_t *end)
{
  p = skip_space(p, end);
  return p == end || cfg_is_comment(p, end);
}

static bool cfg_parse_kv(const uint8_t *p, const uint8_t *end, bool seta,
                         tod_fmt_cfg *cfg)
{
  const uint8_t *key, *value;
  size_t key_len, value_len;
  if (!cfg_parse_token(&p, end, &key, &key_len) || key_len == 0 ||
      !cfg_parse_token(&p, end, &value, &value_len) || !cfg_trailing_ok(p, end))
    return false;
  if (!seta)
    return true;
  if (key_len >= TOD_FMT_CFG_MAX_KEY || value_len >= TOD_FMT_CFG_MAX_VAL)
    return false;
  tod_fmt_cfg_entry entry = {0};
  memcpy(entry.key, key, key_len);
  memcpy(entry.value, value, value_len);
  return cfg_set(cfg, &entry);
}

static bool cfg_parse_exec(const uint8_t *p, const uint8_t *end)
{
  const uint8_t *path;
  size_t len;
  return cfg_parse_token(&p, end, &path, &len) && len != 0 &&
         cfg_trailing_ok(p, end);
}

static bool cfg_validate_line(const uint8_t *p, const uint8_t *stop,
                              tod_fmt_cfg *cfg, bool *saw_seta)
{
  if (p == stop || cfg_is_comment(p, stop))
    return true;
  bool seta = cfg_match_kw(p, stop, "seta");
  if (seta || cfg_match_kw(p, stop, "setr") || cfg_match_kw(p, stop, "bind")) {
    if (!cfg_parse_kv(p + 4, stop, seta, cfg))
      return false;
    *saw_seta |= seta;
    return true;
  }
  return cfg_match_kw(p, stop, "exec") && cfg_parse_exec(p + 4, stop);
}

static bool cfg_parse_body(const uint8_t *p, const uint8_t *end, tod_fmt_cfg *parsed)
{
  bool saw_seta = false;
  p = skip_space(p, end);
  while (p != end) {
    const uint8_t *stop = line_end(p, end);
    if (!cfg_validate_line(p, stop, parsed, &saw_seta))
      return false;
    p = skip_space(stop, end);
  }
  return saw_seta && parsed->count > 0;
}

bool tod_fmt_cfg_parse(tod_fmt_cfg *cfg, const uint8_t *data, size_t len)
{
  if (!cfg || !data || len == 0 || len > TOD_FMT_CFG_MAX_FILE_BYTES)
    return false;
  bool has_non_xml_space, has_del_or_c1;
  if (!printable_text(data, len, &has_non_xml_space, &has_del_or_c1) ||
      has_non_xml_space || has_del_or_c1)
    return false;

  if (len >= 3 && data[0] == 0xef && data[1] == 0xbb && data[2] == 0xbf) {
    data += 3;
    len -= 3;
  }

  tod_fmt_cfg parsed;
  tod_fmt_cfg_init(&parsed);
  if (!cfg_parse_body(skip_space(data, data + len), data + len, &parsed)) {
    tod_fmt_cfg_free(&parsed);
    return false;
  }

  tod_fmt_cfg_free(cfg);
  *cfg = parsed;
  return true;
}

bool tod_fmt_cfg_load_vfs(tod_fmt_cfg *cfg, const tod_vfs *vfs, const char *path)
{
  if (!cfg)
    return false;
  uint8_t *data;
  size_t len;
  if (tod_vfs_read_all(vfs, path, TOD_FMT_CFG_MAX_FILE_BYTES, &data, &len) != TOD_VFS_OK)
    return false;
  bool ok = tod_fmt_cfg_parse(cfg, data, len);
  free(data);
  return ok;
}
