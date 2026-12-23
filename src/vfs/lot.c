/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "lot.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../core/core.h"
#include "core/sha256.h"
#include "platform/platform.h"
#include "vfs/vfs_hash.h"

#define LOT_BLOCK_SIZE 65536u
#define LOT_MAX_DISTANCE 0xbfffu
#define LOT_KEY_STEP UINT32_C(0x29384175)
#define LOT_MAGIC UINT32_C(0xbeefface)
#define LOT_MAX_ENTRIES 1048576u
#define LOT_MAX_PATH_BYTES (16u * 1024u * 1024u)
#define LOT_MAX_PATH_LEN 4096u
#define LOT_MAX_TOTAL_DECOMP_BYTES (UINT64_C(1024) * 1024u * 1024u)

typedef struct lot_verified_span {
  uint64_t wire_len;
  uint8_t sha256[32];
} lot_verified_span;

struct tod_lot {
  tod_lot_info info;
  tod_vfs_hash_key hash_key;
  FILE *fp;
  uint8_t *mem_buf;
  size_t mem_size;
  tod_mutex *io_lock;
  uint64_t *payload_offsets;
  size_t payload_offset_count;
  lot_verified_span *verified_spans;
  tod_lot_entry *entries;
  size_t entry_capacity;
  size_t path_bytes;
  uint32_t *slots; /* Entry index plus one, with zero marking an empty slot. */
  size_t slot_count;
};

typedef struct {
  const uint8_t *src;
  FILE *file;
  size_t remaining;
  bool encrypted;
  bool eof;
  bool saw_short_block;
  uint32_t key;
  size_t max_bytes;
  size_t total;
  size_t read_pos;
  size_t window_used;
  tod_lot_status status;
  _Alignas(4) uint8_t compressed[LOT_BLOCK_SIZE];
  uint8_t window[2u * LOT_BLOCK_SIZE];
} lot_block_stream;

typedef struct {
  char **paths;
  size_t count, capacity, path_bytes;
} lot_dir_list;

static uint32_t lot_u16le(const uint8_t *bytes)
{
  return (uint32_t)bytes[0] | ((uint32_t)bytes[1] << 8);
}

static uint32_t lot_u32le(const uint8_t *bytes)
{
  return lot_u16le(bytes) | (lot_u16le(bytes + 2) << 16);
}

static void lot_store_u32le(uint8_t *bytes, uint32_t value)
{
  for (size_t i = 0; i < 4; ++i) {
    bytes[i] = (uint8_t)value;
    value >>= 8;
  }
}

/* Expansion is bounded by one decoded block, including its base length. */
static bool lot_lzo_extend(const uint8_t **input, const uint8_t *end,
                           size_t *length)
{
  while (*input < end) {
    uint8_t byte = *(*input)++;
    size_t add = byte ? byte : 255u;
    if (add > LOT_BLOCK_SIZE - *length)
      return false;
    *length += add;
    if (byte)
      return true;
  }
  return false;
}

static bool lot_lzo_literals(const uint8_t **input, const uint8_t *end,
                             uint8_t *window, size_t *pos, size_t out_end,
                             size_t length)
{
  if (length > (size_t)(end - *input) || length > out_end - *pos)
    return false;
  memcpy(window + *pos, *input, length);
  *input += length;
  *pos += length;
  return true;
}

static bool lot_lzo_decode(const uint8_t *input, size_t comp, uint8_t *window,
                           size_t pos, size_t decomp)
{
  enum { LITERAL_OR_MATCH, AFTER_LITERAL, MATCH } phase = LITERAL_OR_MATCH;
  const uint8_t *end = input + comp;
  const size_t out_end = pos + decomp;

  if (input < end && *input > 0x11u) {
    size_t length = *input++ - 0x11u;
    if (!lot_lzo_literals(&input, end, window, &pos, out_end, length))
      return false;
    phase = length < 4u ? MATCH : AFTER_LITERAL;
  }

  while (input < end) {
    uint8_t token = *input++;
    size_t length, distance, trailing;

    if (token < 0x10u && phase == LITERAL_OR_MATCH) {
      length = token ? token + 3u : 0x12u;
      if ((!token && !lot_lzo_extend(&input, end, &length)) ||
          !lot_lzo_literals(&input, end, window, &pos, out_end, length))
        return false;
      phase = AFTER_LITERAL;
      continue;
    }

    if (token >= 0x40u) {
      if (input == end)
        return false;
      length = (token >> 5) + 1u;
      distance = ((token >> 2) & 7u) + ((size_t)*input++ << 3) + 1u;
      trailing = token & 3u;
    } else if (token >= 0x20u) {
      length = token & 0x1fu;
      if (!length) {
        length = 0x1fu;
        if (!lot_lzo_extend(&input, end, &length))
          return false;
      }
      if (end - input < 2)
        return false;
      uint32_t offset = lot_u16le(input);
      input += 2;
      length += 2u;
      distance = (offset >> 2) + 1u;
      trailing = offset & 3u;
    } else if (token >= 0x10u) {
      length = token & 7u;
      if (!length) {
        length = 7u;
        if (!lot_lzo_extend(&input, end, &length))
          return false;
      }
      if (end - input < 2)
        return false;
      uint32_t offset = lot_u16le(input);
      input += 2;
      size_t raw_offset = ((token & 8u) ? 0x4000u : 0u) + (offset >> 2);
      if (!raw_offset)
        return token == 0x11u && pos == out_end && input == end;
      length += 2u;
      distance = 0x4000u + raw_offset;
      trailing = offset & 3u;
    } else {
      if (input == end)
        return false;
      length = phase == AFTER_LITERAL ? 3u : 2u;
      distance = (token >> 2) + ((size_t)*input++ << 2) +
                 (phase == AFTER_LITERAL ? 0x801u : 1u);
      trailing = token & 3u;
    }

    if (distance > LOT_MAX_DISTANCE || distance > pos ||
        length > out_end - pos)
      return false;
    /* A match may overlap its destination and extend into the current block. */
    for (size_t i = 0; i < length; ++i, ++pos)
      window[pos] = window[pos - distance];

    if (trailing &&
        !lot_lzo_literals(&input, end, window, &pos, out_end, trailing))
      return false;
    phase = trailing ? MATCH : LITERAL_OR_MATCH;
  }

  return false;
}

static void lot_stream_init(lot_block_stream *stream, const uint8_t *src,
                            FILE *file, size_t remaining, size_t max_bytes,
                            bool encrypted, uint32_t key)
{
  stream->src = src;
  stream->file = file;
  stream->remaining = remaining;
  stream->encrypted = encrypted;
  stream->eof = false;
  stream->saw_short_block = false;
  stream->key = key;
  stream->max_bytes = max_bytes;
  stream->total = 0;
  stream->read_pos = 0;
  stream->window_used = 0;
  stream->status = TOD_LOT_OK;
}

static tod_lot_status lot_source_read(lot_block_stream *stream, uint8_t *out,
                                      size_t length)
{
  if (length > stream->remaining)
    return TOD_LOT_ERR_CORRUPT_DATA;

  if (stream->file) {
    if (fread(out, 1, length, stream->file) != length)
      return ferror(stream->file) ? TOD_LOT_ERR_IO : TOD_LOT_ERR_CORRUPT_DATA;
  } else {
    memcpy(out, stream->src, length);
    stream->src += length;
  }
  stream->remaining -= length;
  return TOD_LOT_OK;
}

/* Called once all bytes of the previous block have been consumed. */
static tod_lot_status lot_block_next(lot_block_stream *stream)
{
  uint8_t header, count_bytes[4];
  tod_lot_status status = lot_source_read(stream, &header, 1);
  if (status != TOD_LOT_OK)
    return status;

  if (stream->encrypted)
    header ^= (uint8_t)stream->key;
  if (!header) {
    stream->eof = true;
    return TOD_LOT_OK;
  }
  if (stream->saw_short_block)
    return TOD_LOT_ERR_FORMAT;

  bool short_count = (header & 0x80u) != 0;
  size_t count_width = short_count ? 2u : 4u;
  status = lot_source_read(stream, count_bytes, count_width);
  if (status != TOD_LOT_OK)
    return status;

  uint32_t count = short_count ? lot_u16le(count_bytes) : lot_u32le(count_bytes);
  if (stream->encrypted) {
    count ^= stream->key;
    stream->key += LOT_KEY_STEP;
  }
  size_t decomp = (count & (short_count ? 0xffu : 0xffffu)) + 1u;
  size_t comp = ((count >> (short_count ? 8u : 16u)) &
                 (short_count ? 0xffu : 0xffffu)) + 1u;
  if (decomp > LOT_BLOCK_SIZE || comp > stream->remaining)
    return TOD_LOT_ERR_CORRUPT_DATA;
  unsigned type = header & 0x7fu;
  if (type != 1u && type != 4u)
    return TOD_LOT_ERR_UNSUPPORTED_CODEC;
  if (decomp > stream->max_bytes - stream->total)
    return TOD_LOT_ERR_LIMIT;

  status = lot_source_read(stream, stream->compressed, comp);
  if (status != TOD_LOT_OK)
    return status;
  size_t aligned_comp = (comp + 3u) & ~(size_t)3u;
  memset(stream->compressed + comp, 0, aligned_comp - comp);
  if (stream->encrypted) {
    for (size_t j = 0; j < aligned_comp; j += 4u) {
      uint8_t *word = stream->compressed + j;
      lot_store_u32le(word, lot_u32le(word) ^ stream->key);
      stream->key += LOT_KEY_STEP;
    }
  }

  /* Move history only when the next block would run out of window space. */
  if (decomp > sizeof(stream->window) - stream->window_used) {
    size_t history = LOT_BLOCK_SIZE;
    memmove(stream->window, stream->window + stream->window_used - history,
            history);
    stream->window_used = history;
  }
  size_t start = stream->window_used;
  if (type == 1u) {
    if (comp != decomp)
      return TOD_LOT_ERR_CORRUPT_DATA;
    memcpy(stream->window + start, stream->compressed, comp);
  } else if (!lot_lzo_decode(stream->compressed, comp, stream->window, start,
                             decomp)) {
    return TOD_LOT_ERR_CORRUPT_DATA;
  }

  stream->read_pos = start;
  stream->window_used = start + decomp;
  stream->total += decomp;
  if (decomp < LOT_BLOCK_SIZE)
    stream->saw_short_block = true;
  return TOD_LOT_OK;
}

tod_lot_status tod_lot_decode_block_stream(const uint8_t *src, size_t src_len,
                                           size_t max_bytes, uint8_t **out_buf,
                                           size_t *out_size)
{
  if (out_buf)
    *out_buf = NULL;
  if (out_size)
    *out_size = 0;
  if (!src || !out_buf || !out_size)
    return TOD_LOT_ERR_ARG;
  if (!src_len)
    return TOD_LOT_ERR_FORMAT;
  if (max_bytes > TOD_LOT_MAX_DECOMP_BYTES)
    max_bytes = TOD_LOT_MAX_DECOMP_BYTES;

  lot_block_stream *stream = calloc(1, sizeof(*stream));
  if (!stream)
    return TOD_LOT_ERR_NOMEM;
  lot_stream_init(stream, src, NULL, src_len, max_bytes, false, 0);

  uint8_t *buf = NULL;
  size_t cap = 0;
  size_t out_len = 0;
  for (;;) {
    tod_lot_status status = lot_block_next(stream);
    if (status != TOD_LOT_OK) {
      free(buf);
      free(stream);
      return status;
    }
    if (stream->eof)
      break;

    size_t chunk = stream->window_used - stream->read_pos;
    if (out_len + chunk > cap) {
      size_t next = cap ? cap : 4096u;
      if (next > max_bytes)
        next = max_bytes;
      while (next < out_len + chunk)
        next = next > max_bytes / 2u ? max_bytes : next * 2u;
      uint8_t *grown = realloc(buf, next + 1u);
      if (!grown) {
        free(buf);
        free(stream);
        return TOD_LOT_ERR_NOMEM;
      }
      buf = grown;
      cap = next;
    }
    if (chunk)
      memcpy(buf + out_len, stream->window + stream->read_pos, chunk);
    stream->read_pos = stream->window_used;
    out_len += chunk;
  }

  if (stream->remaining) {
    free(buf);
    free(stream);
    return TOD_LOT_ERR_FORMAT;
  }
  if (!buf) {
    buf = calloc(1, 1);
    if (!buf) {
      free(stream);
      return TOD_LOT_ERR_NOMEM;
    }
  }
  buf[out_len] = 0;
  *out_buf = buf;
  *out_size = out_len;
  free(stream);
  return TOD_LOT_OK;
}

bool tod_lot_probe_block_stream(const uint8_t *src, size_t src_len,
                                size_t min_decomp, size_t max_decomp,
                                size_t *out_total_decomp)
{
  if (!src || src_len < 2u)
    return false;
  if (max_decomp > TOD_LOT_MAX_DECOMP_BYTES)
    max_decomp = TOD_LOT_MAX_DECOMP_BYTES;
  if (min_decomp > max_decomp)
    return false;

  size_t pos = 0, total = 0;
  bool saw_short = false;
  while (pos < src_len) {
    uint8_t hdr = src[pos++];
    if (hdr == 0u) {
      if (pos != src_len || total < min_decomp)
        return false;
      if (out_total_decomp)
        *out_total_decomp = total;
      return true;
    }
    if (saw_short)
      return false;
    unsigned type = hdr & 0x7fu;
    if (type != 1u && type != 4u)
      return false;

    bool short_count = (hdr & 0x80u) != 0;
    size_t cw = short_count ? 2u : 4u;
    if (src_len - pos < cw)
      return false;
    uint32_t count = short_count ? lot_u16le(src + pos) : lot_u32le(src + pos);
    pos += cw;
    uint32_t mask = short_count ? 0xffu : 0xffffu;
    size_t decomp = (count & mask) + 1u;
    size_t comp = ((count >> (short_count ? 8u : 16u)) & mask) + 1u;
    if (decomp > LOT_BLOCK_SIZE || (type == 1u && comp != decomp) ||
        comp > src_len - pos || decomp > max_decomp - total)
      return false;
    pos += comp;
    total += decomp;
    saw_short = decomp < LOT_BLOCK_SIZE;
  }
  return false;
}

/* A NULL destination skips index data while still validating its blocks. */
static bool lot_index_read(lot_block_stream *stream, uint8_t *out, size_t size)
{
  while (size && stream->status == TOD_LOT_OK) {
    if (stream->read_pos == stream->window_used) {
      if (!stream->eof && stream->remaining)
        stream->status = lot_block_next(stream);
      if (stream->status != TOD_LOT_OK)
        break;
      if (stream->read_pos == stream->window_used) {
        stream->status = TOD_LOT_ERR_FORMAT;
        break;
      }
    }

    size_t count = stream->window_used - stream->read_pos;
    if (count > size)
      count = size;
    if (out) {
      memcpy(out, stream->window + stream->read_pos, count);
      out += count;
    }
    stream->read_pos += count;
    size -= count;
  }
  return stream->status == TOD_LOT_OK;
}

struct tod_lot_stream {
  lot_block_stream inner;
};

tod_lot_status tod_lot_stream_open(const uint8_t *src, size_t src_len,
                                   size_t max_bytes, tod_lot_stream **out_stream)
{
  if (out_stream)
    *out_stream = NULL;
  if (!src || !out_stream)
    return TOD_LOT_ERR_ARG;
  if (!src_len)
    return TOD_LOT_ERR_FORMAT;
  if (max_bytes > TOD_LOT_MAX_DECOMP_BYTES)
    max_bytes = TOD_LOT_MAX_DECOMP_BYTES;

  tod_lot_stream *s = calloc(1, sizeof(*s));
  if (!s)
    return TOD_LOT_ERR_NOMEM;
  lot_stream_init(&s->inner, src, NULL, src_len, max_bytes, false, 0);
  *out_stream = s;
  return TOD_LOT_OK;
}

tod_lot_status tod_lot_stream_read(tod_lot_stream *stream, uint8_t *out, size_t len)
{
  if (!stream || (!out && len > 0u))
    return TOD_LOT_ERR_ARG;
  if (len == 0u)
    return TOD_LOT_OK;
  lot_index_read(&stream->inner, out, len);
  return stream->inner.status;
}

tod_lot_status tod_lot_stream_finish(tod_lot_stream *stream)
{
  if (!stream)
    return TOD_LOT_ERR_ARG;
  if (stream->inner.status != TOD_LOT_OK)
    return stream->inner.status;
  if (stream->inner.read_pos != stream->inner.window_used)
    return TOD_LOT_ERR_FORMAT;
  if (!stream->inner.eof) {
    if (!stream->inner.remaining)
      return TOD_LOT_ERR_CORRUPT_DATA;
    uint8_t header = 0;
    tod_lot_status st = lot_source_read(&stream->inner, &header, 1u);
    if (st != TOD_LOT_OK)
      return st;
    if (header != 0x00u)
      return TOD_LOT_ERR_FORMAT;
    stream->inner.eof = true;
  }
  return stream->inner.remaining ? TOD_LOT_ERR_FORMAT : TOD_LOT_OK;
}

void tod_lot_stream_close(tod_lot_stream *stream)
{
  free(stream);
}

static uint32_t lot_index_number(lot_block_stream *stream, size_t width)
{
  uint8_t bytes[4];
  if (!lot_index_read(stream, bytes, width))
    return 0;
  if (width == 1u)
    return bytes[0];
  if (width == 2u)
    return lot_u16le(bytes);
  return lot_u32le(bytes);
}

static tod_lot_status lot_stream_finish(lot_block_stream *stream,
                                        bool allow_trailing)
{
  if (stream->read_pos != stream->window_used)
    return TOD_LOT_ERR_FORMAT;

  if (!stream->eof) {
    if (!stream->remaining)
      return TOD_LOT_ERR_FORMAT;
    uint8_t header;
    tod_lot_status status = lot_source_read(stream, &header, 1);
    if (status != TOD_LOT_OK)
      return status;
    if (stream->encrypted)
      header ^= (uint8_t)stream->key;
    if (header != 0x00u)
      return TOD_LOT_ERR_FORMAT;
    stream->eof = true;
  }
  if (!allow_trailing && stream->remaining)
    return TOD_LOT_ERR_FORMAT;
  return TOD_LOT_OK;
}

/* Keep the existing FILE-backed stream helpers for archive reads. */

/* Stored paths have no leading separator. */
static bool lot_path_equal(const char *path, const char *stored_path)
{
  while (*path == '/' || *path == '\\')
    ++path;
  for (; *path && *stored_path; ++path, ++stored_path) {
    if (tod_vfs_normalize_path_byte((unsigned char)*path) !=
        tod_vfs_normalize_path_byte((unsigned char)*stored_path))
      return false;
  }
  return *path == *stored_path;
}

static bool lot_validate_segment(const char *name, size_t len, uint32_t version)
{
  if (len == 0 || (len == 1 && name[0] == '.') ||
      (len == 2 && name[0] == '.' && name[1] == '.') ||
      name[len - 1] == '.' || name[len - 1] == ' ')
    return false;
  for (size_t i = 0; i < len; ++i) {
    unsigned char byte = (unsigned char)name[i];
    if (byte < 0x20u || byte == '/' || byte == '\\' ||
        byte == ':' || byte == 0x7fu ||
        (version == 0 && byte >= 0x7fu))
      return false;
  }
  return true;
}

static tod_lot_status lot_read_name(lot_block_stream *stream, uint32_t version,
                                    char **out_name, size_t *out_len)
{
  size_t byte_len = lot_index_number(stream, 1);
  if (byte_len == 0xffu)
    byte_len = lot_index_number(stream, 2);
  if (stream->status != TOD_LOT_OK)
    return stream->status;
  if (version > 1 || (version == 1 && byte_len % 2 != 0))
    return TOD_LOT_ERR_FORMAT;

  size_t capacity = version == 0 ? byte_len : byte_len / 2 * 3;
  char *name = malloc(capacity + 1);
  if (!name)
    return TOD_LOT_ERR_NOMEM;

  size_t len = 0;
  tod_lot_status status = TOD_LOT_OK;
  if (version == 0) {
    if (!lot_index_read(stream, (uint8_t *)name, byte_len))
      status = stream->status;
    len = byte_len;
  } else {
    unsigned char *utf8 = (unsigned char *)name;
    for (size_t i = 0; i < byte_len; i += 2) {
      uint32_t codepoint = lot_index_number(stream, 2);
      if (stream->status != TOD_LOT_OK)
        break;
      if (codepoint >= 0xd800u && codepoint <= 0xdbffu) {
        if (i + 2 == byte_len) {
          status = TOD_LOT_ERR_FORMAT;
          break;
        }
        uint32_t low = lot_index_number(stream, 2);
        if (stream->status != TOD_LOT_OK)
          break;
        if (low < 0xdc00u || low > 0xdfffu) {
          status = TOD_LOT_ERR_FORMAT;
          break;
        }
        codepoint = 0x10000u + ((codepoint - 0xd800u) << 10) + (low - 0xdc00u);
        i += 2;
      } else if (codepoint >= 0xdc00u && codepoint <= 0xdfffu) {
        status = TOD_LOT_ERR_FORMAT;
        break;
      }

      if (codepoint < 0x80u) {
        utf8[len++] = (unsigned char)codepoint;
      } else if (codepoint < 0x800u) {
        utf8[len++] = (unsigned char)(0xc0u | (codepoint >> 6));
        utf8[len++] = (unsigned char)(0x80u | (codepoint & 0x3fu));
      } else if (codepoint < 0x10000u) {
        utf8[len++] = (unsigned char)(0xe0u | (codepoint >> 12));
        utf8[len++] = (unsigned char)(0x80u | ((codepoint >> 6) & 0x3fu));
        utf8[len++] = (unsigned char)(0x80u | (codepoint & 0x3fu));
      } else {
        utf8[len++] = (unsigned char)(0xf0u | (codepoint >> 18));
        utf8[len++] = (unsigned char)(0x80u | ((codepoint >> 12) & 0x3fu));
        utf8[len++] = (unsigned char)(0x80u | ((codepoint >> 6) & 0x3fu));
        utf8[len++] = (unsigned char)(0x80u | (codepoint & 0x3fu));
      }
    }
    if (stream->status != TOD_LOT_OK)
      status = stream->status;
  }

  if (status == TOD_LOT_OK && !lot_validate_segment(name, len, version))
    status = TOD_LOT_ERR_PATH;
  if (status != TOD_LOT_OK) {
    free(name);
    return status;
  }
  name[len] = '\0';
  *out_name = name;
  *out_len = len;
  return TOD_LOT_OK;
}

static tod_lot_status lot_rehash(tod_lot *lot)
{
  size_t count = lot->slot_count ? lot->slot_count * 2 : 1024u;
  uint32_t *slots = calloc(count, sizeof(*slots));
  if (!slots)
    return TOD_LOT_ERR_NOMEM;

  for (size_t i = 0; i < lot->info.entry_count; ++i) {
    uint64_t hash = tod_vfs_hash_path(&lot->hash_key, lot->entries[i].path);
    size_t slot = (size_t)hash & (count - 1);
    while (slots[slot])
      slot = (slot + 1) & (count - 1);
    slots[slot] = (uint32_t)(i + 1);
  }
  free(lot->slots);
  lot->slots = slots;
  lot->slot_count = count;
  return TOD_LOT_OK;
}

static tod_lot_status lot_add_entry(tod_lot *lot, const lot_dir_list *dirs,
                                    const char *full_path,
                                    uint32_t size, uint32_t offset, uint32_t flags)
{
  uint64_t hash = tod_vfs_hash_path(&lot->hash_key, full_path);
  size_t slot = 0;
  if (lot->slot_count) {
    size_t mask = lot->slot_count - 1;
    slot = (size_t)hash & mask;
    while (lot->slots[slot]) {
      const char *stored = lot->entries[lot->slots[slot] - 1].path;
      if (lot_path_equal(full_path, stored))
        return TOD_LOT_ERR_DUP_PATH;
      slot = (slot + 1) & mask;
    }
  }

  size_t count = lot->info.entry_count;
  if (count >= LOT_MAX_ENTRIES)
    return TOD_LOT_ERR_LIMIT;
  if (count >= lot->slot_count / 2) {
    tod_lot_status status = lot_rehash(lot);
    if (status != TOD_LOT_OK)
      return status;
    size_t mask = lot->slot_count - 1;
    slot = (size_t)hash & mask;
    while (lot->slots[slot])
      slot = (slot + 1) & mask;
  }
  if (count == lot->entry_capacity) {
    size_t capacity = count ? count * 2 : 1024u;
    tod_lot_entry *entries = realloc(lot->entries, capacity * sizeof(*entries));
    if (!entries)
      return TOD_LOT_ERR_NOMEM;
    lot->entries = entries;
    lot->entry_capacity = capacity;
  }

  while (*full_path == '/' || *full_path == '\\')
    ++full_path;
  size_t len = strlen(full_path);
  if (len > LOT_MAX_PATH_LEN ||
      len + 1u > LOT_MAX_PATH_BYTES - (lot->path_bytes + dirs->path_bytes))
    return TOD_LOT_ERR_LIMIT;
  char *path = malloc(len + 1);
  if (!path)
    return TOD_LOT_ERR_NOMEM;
  memcpy(path, full_path, len + 1);
  for (size_t i = 0; i < len; ++i) {
    if (path[i] == '\\')
      path[i] = '/';
  }

  lot->entries[count] = (tod_lot_entry){path, size, offset, flags};
  lot->slots[slot] = (uint32_t)(count + 1);
  lot->info.entry_count = count + 1;
  lot->path_bytes += len + 1;
  return TOD_LOT_OK;
}

static char *lot_join_path(const char *prefix, size_t prefix_len,
                           const char *name, size_t name_len, bool directory)
{
  size_t len = prefix_len + name_len;
  char *path = malloc(len + (directory ? 2u : 1u));
  if (!path)
    return NULL;
  if (prefix_len)
    memcpy(path, prefix, prefix_len);
  memcpy(path + prefix_len, name, name_len);
  if (directory)
    path[len++] = '/';
  path[len] = '\0';
  return path;
}

static void lot_dir_list_free(lot_dir_list *dirs)
{
  for (size_t i = 0; i < dirs->count; ++i)
    free(dirs->paths[i]);
  free(dirs->paths);
}

static tod_lot_status lot_dir_list_push(lot_dir_list *dirs, const tod_lot *lot,
                                       const char *prefix, size_t len)
{
  if (lot->info.entry_count + dirs->count >= LOT_MAX_ENTRIES ||
      len > LOT_MAX_PATH_LEN ||
      len + 1u > LOT_MAX_PATH_BYTES - (lot->path_bytes + dirs->path_bytes))
    return TOD_LOT_ERR_LIMIT;
  if (dirs->count == dirs->capacity) {
    size_t capacity = dirs->capacity ? dirs->capacity * 2u : 16u;
    char **paths = realloc(dirs->paths, capacity * sizeof(*paths));
    if (!paths)
      return TOD_LOT_ERR_NOMEM;
    dirs->paths = paths;
    dirs->capacity = capacity;
  }
  char *dir_path = malloc(len + 1u);
  if (!dir_path)
    return TOD_LOT_ERR_NOMEM;
  for (size_t i = 0; i < len; ++i)
    dir_path[i] = prefix[i] == '\\' ? '/' : prefix[i];
  dir_path[len] = '\0';
  dirs->paths[dirs->count++] = dir_path;
  dirs->path_bytes += len + 1u;
  return TOD_LOT_OK;
}

static tod_lot_status lot_read_dir(tod_lot *lot, lot_block_stream *stream,
                                   lot_dir_list *dirs,
                                   const char *prefix, size_t prefix_len,
                                   unsigned depth)
{
  if (depth > TOD_LOT_MAX_DIR_DEPTH)
    return TOD_LOT_ERR_LIMIT;
  uint32_t version = lot->info.version;
  uint32_t file_count = lot_index_number(stream, 4);
  if (stream->status != TOD_LOT_OK)
    return stream->status;
  if (file_count > LOT_MAX_ENTRIES - (lot->info.entry_count + dirs->count))
    return TOD_LOT_ERR_LIMIT;

  for (uint32_t i = 0; i < file_count; ++i) {
    char *name;
    size_t name_len;
    tod_lot_status status = lot_read_name(stream, version, &name, &name_len);
    if (status != TOD_LOT_OK)
      return status;

    uint32_t size = 0;
    uint32_t offset = 0;
    uint32_t flags;
    if (version == 0) {
      size = lot_index_number(stream, 4);
      offset = lot_index_number(stream, 4);
      flags = lot_index_number(stream, 4);
    } else {
      flags = lot_index_number(stream, 4);
      if ((flags & 6u) == 0u) {
        size = lot_index_number(stream, 4);
        offset = lot_index_number(stream, 4);
      }
    }
    uint32_t extra_len = lot_index_number(stream, 4);
    if (stream->status != TOD_LOT_OK || !lot_index_read(stream, NULL, extra_len)) {
      free(name);
      return stream->status;
    }
    if ((flags & 6u) == 0u &&
        ((uint64_t)offset > lot->info.index_offset ||
         ((flags & TOD_LOT_FLAG_RAW) &&
          (uint64_t)offset + size > lot->info.index_offset))) {
      free(name);
      return TOD_LOT_ERR_FORMAT;
    }

    if (prefix_len + name_len > LOT_MAX_PATH_LEN) {
      free(name);
      return TOD_LOT_ERR_LIMIT;
    }
    char *full_path = lot_join_path(prefix, prefix_len, name, name_len, false);
    free(name);
    if (!full_path)
      return TOD_LOT_ERR_NOMEM;
    status = lot_add_entry(lot, dirs, full_path, size, offset, flags);
    free(full_path);
    if (status != TOD_LOT_OK)
      return status;
  }

  uint32_t subdir_count = lot_index_number(stream, 4);
  if (stream->status != TOD_LOT_OK)
    return stream->status;
  if (subdir_count > LOT_MAX_ENTRIES - (lot->info.entry_count + dirs->count))
    return TOD_LOT_ERR_LIMIT;
  /* Repeated subdirectory names (e.g., dual root "Characters" in Patch3.lot)
   * intentionally merge under the shared normalized prefix; full normalized
   * file paths remain unique and disjoint from all directory paths. */
  for (uint32_t i = 0; i < subdir_count; ++i) {
    char *name;
    size_t name_len;
    tod_lot_status status = lot_read_name(stream, version, &name, &name_len);
    if (status != TOD_LOT_OK)
      return status;
    char *next_prefix = lot_join_path(prefix, prefix_len, name, name_len, true);
    free(name);
    if (!next_prefix)
      return TOD_LOT_ERR_NOMEM;
    size_t len = prefix_len + name_len;
    status = lot_dir_list_push(dirs, lot, next_prefix, len);
    if (status == TOD_LOT_OK)
      status = lot_read_dir(lot, stream, dirs, next_prefix, len + 1u, depth + 1u);
    free(next_prefix);
    if (status != TOD_LOT_OK)
      return status;
  }
  return TOD_LOT_OK;
}

void tod_lot_close(tod_lot *lot)
{
  if (!lot)
    return;
  for (size_t i = 0; i < lot->info.entry_count; ++i)
    free((void *)lot->entries[i].path);
  free(lot->entries);
  free(lot->slots);
  tod_mutex_destroy(lot->io_lock);
  if (lot->fp)
    fclose(lot->fp);
  free(lot->mem_buf);
  free(lot->payload_offsets);
  free(lot->verified_spans);
  free(lot);
}

const char *tod_lot_status_str(tod_lot_status status)
{
  switch (status) {
  case TOD_LOT_OK: return "Success";
  case TOD_LOT_ERR_ARG: return "Invalid argument";
  case TOD_LOT_ERR_IO: return "I/O error";
  case TOD_LOT_ERR_FORMAT: return "Invalid archive format";
  case TOD_LOT_ERR_UNSUPPORTED_CODEC: return "Unsupported compression codec";
  case TOD_LOT_ERR_CORRUPT_DATA: return "Corrupt archive data";
  case TOD_LOT_ERR_PATH: return "Invalid entry path";
  case TOD_LOT_ERR_DUP_PATH: return "Duplicate entry path";
  case TOD_LOT_ERR_LIMIT: return "Size or archive limit exceeded";
  case TOD_LOT_ERR_NOT_FOUND: return "Entry payload not found";
  case TOD_LOT_ERR_NOMEM: return "Out of memory";
  case TOD_LOT_ERR_SHA256: return "SHA-256 digest mismatch";
  }
  return "Unknown LOT status";
}

bool tod_lot_info_get(const tod_lot *lot, tod_lot_info *out_info)
{
  if (!lot || !out_info)
    return false;
  *out_info = lot->info;
  return true;
}

size_t tod_lot_count(const tod_lot *lot)
{
  return lot ? lot->info.entry_count : 0;
}

bool tod_lot_entry_at(const tod_lot *lot, size_t index, tod_lot_entry *out_entry)
{
  if (!lot || !out_entry || index >= lot->info.entry_count)
    return false;
  *out_entry = lot->entries[index];
  return true;
}

const tod_lot_entry *tod_lot_find(const tod_lot *lot, const char *path)
{
  if (!lot || !path)
    return NULL;
  while (*path == '/' || *path == '\\')
    ++path;
  if (!*path || !lot->slot_count)
    return NULL;

  size_t mask = lot->slot_count - 1;
  size_t slot = (size_t)tod_vfs_hash_path(&lot->hash_key, path) & mask;
  while (lot->slots[slot]) {
    const tod_lot_entry *entry = &lot->entries[lot->slots[slot] - 1];
    if (lot_path_equal(path, entry->path))
      return entry;
    slot = (slot + 1) & mask;
  }
  return NULL;
}

static int lot_compare_offsets(const void *left, const void *right)
{
  uint64_t a = *(const uint64_t *)left;
  uint64_t b = *(const uint64_t *)right;
  return (a > b) - (a < b);
}

static tod_lot_status lot_read_snapshot(tod_lot *lot, FILE *fp)
{
  size_t capacity = 0;
  while (lot->mem_size < TOD_LOT_MAX_VERIFIED_BYTES) {
    if (lot->mem_size == capacity) {
      size_t next = capacity ? 2u * capacity : LOT_BLOCK_SIZE;
      if (next > TOD_LOT_MAX_VERIFIED_BYTES)
        next = TOD_LOT_MAX_VERIFIED_BYTES;
      uint8_t *buf = realloc(lot->mem_buf, next);
      if (!buf)
        return TOD_LOT_ERR_NOMEM;
      lot->mem_buf = buf;
      capacity = next;
    }
    size_t chunk = capacity - lot->mem_size;
    if (chunk > LOT_BLOCK_SIZE)
      chunk = LOT_BLOCK_SIZE;
    size_t count = fread(lot->mem_buf + lot->mem_size, 1, chunk, fp);
    lot->mem_size += count;
    if (ferror(fp))
      return TOD_LOT_ERR_IO;
    if (count < chunk)
      return TOD_LOT_OK;
  }
  int extra = fgetc(fp);
  if (ferror(fp))
    return TOD_LOT_ERR_IO;
  return extra == EOF ? TOD_LOT_OK : TOD_LOT_ERR_LIMIT;
}

typedef struct {
  bool seen;
  bool is_raw;
  uint32_t target_size;
} lot_span_meta;

typedef struct {
  FILE *fp;
  const uint8_t *mem;
  uint8_t *buffer;
  size_t next, used;
  uint64_t pos, file_size, index_offset, index_size;
  const uint8_t *index_raw, *trailer;
  tod_sha256_ctx whole_ctx;
  tod_sha256_ctx *span_ctx;
} lot_pass_reader;

static bool lot_pass_matches(const lot_pass_reader *r, size_t length,
                             uint64_t start, uint64_t end,
                             const uint8_t *expected)
{
  uint64_t first = r->pos > start ? r->pos : start;
  uint64_t last = r->pos + length < end ? r->pos + length : end;
  return first >= last ||
         memcmp(r->buffer + (size_t)(first - r->pos),
                expected + (size_t)(first - start), (size_t)(last - first)) == 0;
}

static tod_lot_status lot_pass_read(lot_pass_reader *r, uint8_t *dst, uint64_t n)
{
  if (n > r->file_size - r->pos)
    return TOD_LOT_ERR_FORMAT;

  if (r->mem) {
    if (dst && n)
      memcpy(dst, r->mem + r->pos, (size_t)n);
    r->pos += n;
    return TOD_LOT_OK;
  }

  while (n) {
    if (r->next == r->used) {
      uint64_t remaining = r->file_size - r->pos;
      size_t length = remaining < LOT_BLOCK_SIZE ? (size_t)remaining
                                                  : LOT_BLOCK_SIZE;
      if (fread(r->buffer, 1, length, r->fp) != length)
        return ferror(r->fp) ? TOD_LOT_ERR_IO : TOD_LOT_ERR_SHA256;

      uint64_t trailer_offset = r->index_offset + r->index_size;
      if ((r->index_raw && !lot_pass_matches(r, length, r->index_offset,
                                             trailer_offset, r->index_raw)) ||
          (r->trailer && !lot_pass_matches(r, length, trailer_offset,
                                           r->file_size, r->trailer)))
        return TOD_LOT_ERR_SHA256;

      tod_sha256_update(&r->whole_ctx, r->buffer, length);
      r->next = 0;
      r->used = length;
    }

    size_t count = r->used - r->next;
    if (count > n)
      count = (size_t)n;
    const uint8_t *src = r->buffer + r->next;
    if (r->span_ctx)
      tod_sha256_update(r->span_ctx, src, count);
    if (dst) {
      memcpy(dst, src, count);
      dst += count;
    }
    r->next += count;
    r->pos += count;
    n -= count;
  }
  return TOD_LOT_OK;
}

typedef struct {
  _Alignas(4) uint8_t compressed[LOT_BLOCK_SIZE];
  uint8_t window[2u * LOT_BLOCK_SIZE];
} lot_scan_scratch;

static tod_lot_status lot_pass_scan_blocks(lot_pass_reader *r,
                                          lot_scan_scratch *scratch, uint64_t limit,
                                          uint32_t target_size, bool encrypted,
                                          uint32_t key)
{
  uint64_t start = r->pos;
  uint64_t end = start + limit;
  uint32_t total = 0;
  size_t window_used = 0;
  bool saw_short = false;

  while (r->pos < end) {
    uint8_t header, count_bytes[4];
    tod_lot_status status = lot_pass_read(r, &header, 1u);
    if (status != TOD_LOT_OK)
      return status;
    if (encrypted)
      header ^= (uint8_t)key;
    if (!header)
      return total == target_size ? TOD_LOT_OK : TOD_LOT_ERR_FORMAT;
    if (saw_short)
      return TOD_LOT_ERR_FORMAT;

    unsigned type = header & 0x7fu;
    if (type != 1u && type != 4u)
      return TOD_LOT_ERR_UNSUPPORTED_CODEC;
    bool short_count = (header & 0x80u) != 0;
    size_t width = short_count ? 2u : 4u;
    if (width > end - r->pos)
      break;

    status = lot_pass_read(r, count_bytes, width);
    if (status != TOD_LOT_OK)
      return status;
    uint32_t count = short_count ? lot_u16le(count_bytes) : lot_u32le(count_bytes);
    if (encrypted) {
      count ^= key;
      key += LOT_KEY_STEP;
    }
    uint32_t mask = short_count ? 0xffu : 0xffffu;
    uint32_t decomp = (count & mask) + 1u;
    uint32_t comp = ((count >> (short_count ? 8u : 16u)) & mask) + 1u;
    if (type == 1u && comp != decomp)
      return TOD_LOT_ERR_FORMAT;
    if (comp > end - r->pos)
      break;
    if (decomp > LOT_BLOCK_SIZE || decomp > target_size - total)
      return TOD_LOT_ERR_FORMAT;

    total += decomp;
    saw_short = decomp < LOT_BLOCK_SIZE;
    if (!scratch) {
      status = lot_pass_read(r, NULL, comp);
      if (status != TOD_LOT_OK)
        return status;
      if (encrypted)
        key += ((comp + 3u) / 4u) * LOT_KEY_STEP;
      continue;
    }

    if (decomp > sizeof(scratch->window) - window_used) {
      size_t history = LOT_BLOCK_SIZE;
      memmove(scratch->window, scratch->window + window_used - history, history);
      window_used = history;
    }

    status = lot_pass_read(r, scratch->compressed, comp);
    if (status != TOD_LOT_OK)
      return status;
    if (encrypted) {
      size_t aligned_comp = (comp + 3u) & ~(size_t)3u;
      memset(scratch->compressed + comp, 0, aligned_comp - comp);
      for (size_t j = 0; j < aligned_comp; j += 4u) {
        uint8_t *word = scratch->compressed + j;
        lot_store_u32le(word, lot_u32le(word) ^ key);
        key += LOT_KEY_STEP;
      }
    }
    if (type == 1u) {
      memcpy(scratch->window + window_used, scratch->compressed, comp);
    } else if (!lot_lzo_decode(scratch->compressed, comp, scratch->window,
                               window_used, decomp)) {
      return TOD_LOT_ERR_CORRUPT_DATA;
    }
    window_used += decomp;
  }
  return TOD_LOT_ERR_FORMAT;
}

static tod_lot_status lot_verify_pass(
    FILE *fp, uint64_t file_size, uint64_t index_offset,
    const uint8_t *index_raw, size_t index_size, const uint8_t trailer[4],
    const uint8_t expected_sha256[32], const tod_lot *lot,
    const lot_span_meta *meta, size_t span_count)
{
  if (fseek(fp, 0, SEEK_SET) != 0)
    return TOD_LOT_ERR_IO;

  lot_pass_reader r = {
    .fp = fp,
    .buffer = malloc(LOT_BLOCK_SIZE),
    .file_size = file_size,
    .index_offset = index_raw ? index_offset :
                    file_size >= 4u ? file_size - 4u : file_size,
    .index_size = index_size,
    .index_raw = index_raw,
    .trailer = file_size >= 4u ? trailer : NULL
  };
  if (!r.buffer)
    return TOD_LOT_ERR_NOMEM;

  tod_sha256_init(&r.whole_ctx);
  tod_sha256_ctx span_ctx;
  tod_lot_status status = TOD_LOT_OK;
  lot_scan_scratch *scratch = NULL;
  uint8_t *wire_buf = NULL;
  size_t wire_cap = 0;
  tod_lot_status framing_status = TOD_LOT_OK;
  for (size_t k = 0; k < span_count; ++k) {
    uint64_t start = lot->payload_offsets[k];
    uint64_t limit = lot->payload_offsets[k + 1u] - start;
    status = lot_pass_read(&r, NULL, start - r.pos);
    if (status != TOD_LOT_OK)
      goto done;

    tod_sha256_init(&span_ctx);
    r.span_ctx = &span_ctx;
    if (meta[k].is_raw) {
      status = meta[k].target_size > limit ? TOD_LOT_ERR_FORMAT :
               lot_pass_read(&r, NULL, meta[k].target_size);
    } else {
      status = lot_pass_scan_blocks(&r, NULL, limit, meta[k].target_size,
                                    lot->info.encrypted, lot->info.initial_key);
    }
    r.span_ctx = NULL;
    if (status == TOD_LOT_ERR_FORMAT || status == TOD_LOT_ERR_UNSUPPORTED_CODEC ||
        status == TOD_LOT_ERR_CORRUPT_DATA || status == TOD_LOT_ERR_LIMIT) {
      framing_status = status;
      break;
    }
    if (status != TOD_LOT_OK)
      goto done;

    lot_verified_span *span = &lot->verified_spans[k];
    span->wire_len = r.pos - start;
    if (span->wire_len > TOD_LOT_MAX_RAW_BYTES) {
      framing_status = TOD_LOT_ERR_LIMIT;
      break;
    }
    tod_sha256_final(&span_ctx, span->sha256);
  }

  status = lot_pass_read(&r, NULL, file_size - r.pos);
  if (status == TOD_LOT_OK) {
    int extra = fgetc(fp);
    uint8_t actual[32];
    tod_sha256_final(&r.whole_ctx, actual);
    if (ferror(fp))
      status = TOD_LOT_ERR_IO;
    else if (extra != EOF || !tod_sha256_eq(actual, expected_sha256))
      status = TOD_LOT_ERR_SHA256;
    else
      status = framing_status;
  }

  if (status == TOD_LOT_OK && span_count > 0) {
    scratch = malloc(sizeof(*scratch));
    if (!scratch) {
      status = TOD_LOT_ERR_NOMEM;
      goto done;
    }
    for (size_t k = 0; k < span_count; ++k) {
      if (meta[k].is_raw)
        continue;
      const lot_verified_span *span = &lot->verified_spans[k];
      if (span->wire_len == 0) {
        status = TOD_LOT_ERR_FORMAT;
        break;
      }
      if (span->wire_len > SIZE_MAX || span->wire_len > TOD_LOT_MAX_RAW_BYTES) {
        status = TOD_LOT_ERR_LIMIT;
        break;
      }
      size_t wire_len = (size_t)span->wire_len;
      if (wire_len > wire_cap) {
        uint8_t *next = realloc(wire_buf, wire_len);
        if (!next) {
          status = TOD_LOT_ERR_NOMEM;
          break;
        }
        wire_buf = next;
        wire_cap = wire_len;
      }
      clearerr(fp);
      if (fseek(fp, (long)lot->payload_offsets[k], SEEK_SET) != 0) {
        status = TOD_LOT_ERR_IO;
        break;
      }
      size_t read_len = fread(wire_buf, 1, wire_len, fp);
      if (ferror(fp) || read_len != wire_len) {
        status = ferror(fp) ? TOD_LOT_ERR_IO : TOD_LOT_ERR_SHA256;
        break;
      }
      uint8_t span_actual[32];
      tod_sha256_bytes(wire_buf, wire_len, span_actual);
      if (!tod_sha256_eq(span_actual, span->sha256)) {
        status = TOD_LOT_ERR_SHA256;
        break;
      }
      lot_pass_reader mem_r = {.mem = wire_buf, .file_size = wire_len};
      status = lot_pass_scan_blocks(&mem_r, scratch, wire_len, meta[k].target_size,
                                    lot->info.encrypted, lot->info.initial_key);
      if (status != TOD_LOT_OK)
        break;
    }
  }

done:
  free(wire_buf);
  free(scratch);
  free(r.buffer);
  return status;
}

tod_lot_status tod_lot_open(const char *path, tod_lot **out_lot)
{
  return tod_lot_open_verified(path, NULL, out_lot);
}

static bool lot_find_payload_end(const tod_lot *lot, uint64_t offset,
                                 uint64_t *out_end, size_t *out_idx)
{
  size_t idx = 0;
  size_t end = lot->payload_offset_count;
  while (idx < end) {
    size_t mid = idx + (end - idx) / 2u;
    if (lot->payload_offsets[mid] < offset)
      idx = mid + 1u;
    else
      end = mid;
  }
  if (idx + 1u >= lot->payload_offset_count ||
      lot->payload_offsets[idx] != offset)
    return false;

  *out_end = lot->payload_offsets[idx + 1u];
  if (out_idx)
    *out_idx = idx;
  return true;
}

static tod_lot_status lot_build_span_meta(const tod_lot *lot, lot_span_meta *meta)
{
  uint64_t total_decomp = 0;
  for (size_t i = 0; i < lot->info.entry_count; ++i) {
    const tod_lot_entry *entry = &lot->entries[i];
    bool raw = (entry->flags & TOD_LOT_FLAG_RAW) != 0;
    if ((entry->flags & (TOD_LOT_FLAG_DELETED | TOD_LOT_FLAG_NO_PAYLOAD)) ||
        (raw && !entry->size))
      continue;
    uint32_t max_size = raw ? TOD_LOT_MAX_RAW_BYTES : TOD_LOT_MAX_DECOMP_BYTES;
    if (entry->size > max_size)
      return TOD_LOT_ERR_LIMIT;

    uint64_t end;
    size_t idx;
    if (!lot_find_payload_end(lot, entry->offset, &end, &idx))
      return TOD_LOT_ERR_FORMAT;
    if (raw && (uint64_t)entry->offset + entry->size > end)
      return TOD_LOT_ERR_FORMAT;
    lot_span_meta *slot = &meta[idx];
    if (slot->seen && (slot->is_raw != raw || slot->target_size != entry->size))
      return TOD_LOT_ERR_FORMAT;
    if (!slot->seen) {
      if (!raw) {
        if (entry->size > LOT_MAX_TOTAL_DECOMP_BYTES - total_decomp)
          return TOD_LOT_ERR_LIMIT;
        total_decomp += entry->size;
      }
      slot->seen = true;
      slot->is_raw = raw;
      slot->target_size = entry->size;
    }
  }
  return TOD_LOT_OK;
}

tod_lot_status tod_lot_open_verified(const char *path,
                                     const uint8_t expected_sha256[32],
                                     tod_lot **out_lot)
{
  if (!out_lot)
    return TOD_LOT_ERR_ARG;
  *out_lot = NULL;
  if (!path || !*path)
    return TOD_LOT_ERR_ARG;

  tod_lot *lot = calloc(1, sizeof(*lot));
  if (!lot)
    return TOD_LOT_ERR_NOMEM;
  if (!tod_vfs_hash_key_init(&lot->hash_key)) {
    free(lot);
    return TOD_LOT_ERR_IO;
  }

  FILE *fp = NULL;
  uint64_t stat_size = 0;
  tod_platform_open_status open_st = tod_platform_open_regular_ro(path, &fp, &stat_size);
  uint8_t *index_raw = NULL;
  lot_block_stream *stream = NULL;
  lot_dir_list dirs = {0};
  tod_lot_status status = TOD_LOT_ERR_IO;
  if (open_st != TOD_PLATFORM_OPEN_OK) {
    if (open_st == TOD_PLATFORM_OPEN_NOT_REGULAR)
      status = TOD_LOT_ERR_FORMAT;
    goto done;
  }
  if (stat_size > 0x7fffffffULL) {
    status = TOD_LOT_ERR_FORMAT;
    goto done;
  }
  if (expected_sha256 && setvbuf(fp, NULL, _IONBF, 0) != 0)
    goto done;
  if (expected_sha256) {
    if (stat_size <= TOD_LOT_MAX_VERIFIED_BYTES) {
      status = lot_read_snapshot(lot, fp);
      if (status == TOD_LOT_ERR_LIMIT) {
        free(lot->mem_buf);
        lot->mem_buf = NULL;
        lot->mem_size = 0;
      } else {
        fclose(fp);
        fp = NULL;
        if (status != TOD_LOT_OK)
          goto done;
        uint8_t actual[32];
        tod_sha256_bytes(lot->mem_buf, lot->mem_size, actual);
        if (!tod_sha256_eq(actual, expected_sha256)) {
          status = TOD_LOT_ERR_SHA256;
          goto done;
        }
      }
    }
  }
  status = TOD_LOT_ERR_IO;
  uint64_t file_size;
  if (lot->mem_buf) {
    file_size = lot->mem_size;
  } else {
    if (fseek(fp, 0, SEEK_END) != 0)
      goto done;
    long end = ftell(fp);
    if (end < 0)
      goto done;
    file_size = (uint64_t)end;
  }
  bool verified_stream = expected_sha256 && !lot->mem_buf;
  if (file_size > 0x7fffffffULL) {
    status = TOD_LOT_ERR_FORMAT;
    goto done;
  }

  uint8_t trailer[4] = {0};
  uint32_t index_size = 0;
  uint64_t index_offset = 0;
  if (file_size >= sizeof(trailer)) {
    if (lot->mem_buf) {
      memcpy(trailer, lot->mem_buf + (lot->mem_size - sizeof(trailer)),
             sizeof(trailer));
    } else {
      if (fseek(fp, (long)(file_size - sizeof(trailer)), SEEK_SET) != 0)
        goto done;
      if (fread(trailer, 1, sizeof(trailer), fp) != sizeof(trailer)) {
        if (verified_stream && !ferror(fp))
          status = TOD_LOT_ERR_SHA256;
        goto done;
      }
    }
    uint32_t candidate = lot_u32le(trailer);
    if (candidate >= 4u && candidate <= TOD_LOT_MAX_DECOMP_BYTES &&
        (uint64_t)candidate + 4ULL <= file_size) {
      index_size = candidate;
      index_offset = file_size - 4ULL - index_size;
      if (lot->mem_buf) {
        index_raw = lot->mem_buf + index_offset;
      } else {
        index_raw = malloc(index_size);
        if (!index_raw) {
          status = TOD_LOT_ERR_NOMEM;
          goto done;
        }
        if (fseek(fp, (long)index_offset, SEEK_SET) != 0)
          goto done;
        if (fread(index_raw, 1, index_size, fp) != index_size) {
          if (verified_stream && !ferror(fp))
            status = TOD_LOT_ERR_SHA256;
          goto done;
        }
      }
    }
  }
  if (verified_stream) {
    status = lot_verify_pass(fp, file_size, index_offset, index_raw, index_size,
                             trailer, expected_sha256, NULL, NULL, 0u);
    if (status != TOD_LOT_OK)
      goto done;
  }
  if (!index_raw) {
    status = TOD_LOT_ERR_FORMAT;
    goto done;
  }
  stream = calloc(1, sizeof(*stream));
  if (!stream) {
    status = TOD_LOT_ERR_NOMEM;
    goto done;
  }
  lot_stream_init(stream, index_raw, NULL, index_size,
                  TOD_LOT_MAX_DECOMP_BYTES, false, 0);

  tod_lot_info info = {
    .file_size = file_size,
    .index_size = index_size,
    .index_offset = index_offset
  };
  uint32_t w0 = lot_index_number(stream, 4);
  status = stream->status;
  if (status != TOD_LOT_OK)
    goto done;
  if (w0 == 1u) {
    info.version = 1u;
    uint32_t magic = lot_index_number(stream, 4);
    status = stream->status;
    if (status != TOD_LOT_OK)
      goto done;
    if (magic != LOT_MAGIC) {
      status = TOD_LOT_ERR_FORMAT;
      goto done;
    }
    info.archive_flags = lot_index_number(stream, 4);
    status = stream->status;
    if (status != TOD_LOT_OK)
      goto done;
    if (info.archive_flags & 1u) {
      uint32_t key_obf = lot_index_number(stream, 4);
      status = stream->status;
      if (status != TOD_LOT_OK)
        goto done;
      if (index_size < 20u || index_raw[0] != 0x81u ||
          index_raw[1] != 0x0fu || index_raw[2] != 0x0fu ||
          index_raw[19] != 0x00u ||
          stream->remaining != (size_t)index_size - 19u) {
        status = TOD_LOT_ERR_FORMAT;
        goto done;
      }
      status = lot_stream_finish(stream, true);
      if (status != TOD_LOT_OK)
        goto done;
      if (stream->remaining != (size_t)index_size - 20u) {
        status = TOD_LOT_ERR_FORMAT;
        goto done;
      }

      uint32_t offset = (uint32_t)index_offset;
      info.encrypted = true;
      info.initial_key = key_obf ^ (13u * offset * offset);
      lot_stream_init(stream, index_raw + 20u, NULL, (size_t)index_size - 20u,
                      TOD_LOT_MAX_DECOMP_BYTES, true, info.initial_key);
    }
  } else if (w0 != LOT_MAGIC) {
    status = TOD_LOT_ERR_FORMAT;
    goto done;
  }

  lot->info = info;
  status = lot_read_dir(lot, stream, &dirs, "", 0u, 0u);
  if (status == TOD_LOT_OK)
    status = lot_stream_finish(stream, false);
  if (status != TOD_LOT_OK)
    goto done;

  for (size_t i = 0; i < dirs.count; ++i) {
    if (tod_lot_find(lot, dirs.paths[i]) != NULL) {
      status = TOD_LOT_ERR_DUP_PATH;
      goto done;
    }
  }

  uint64_t *offsets = malloc((lot->info.entry_count + 1u) * sizeof(*offsets));
  if (!offsets) {
    status = TOD_LOT_ERR_NOMEM;
    goto done;
  }
  lot->payload_offsets = offsets;
  size_t count = 0;
  for (size_t i = 0; i < lot->info.entry_count; ++i) {
    const tod_lot_entry *entry = &lot->entries[i];
    if ((entry->flags & (TOD_LOT_FLAG_DELETED | TOD_LOT_FLAG_NO_PAYLOAD)) ||
        (!entry->size && (entry->flags & TOD_LOT_FLAG_RAW)))
      continue;
    if ((uint64_t)entry->offset >= lot->info.index_offset) {
      status = TOD_LOT_ERR_FORMAT;
      goto done;
    }
    offsets[count++] = entry->offset;
  }
  offsets[count++] = lot->info.index_offset;
  qsort(offsets, count, sizeof(*offsets), lot_compare_offsets);
  size_t unique = 1;
  for (size_t i = 1; i < count; ++i) {
    if (offsets[i] != offsets[unique - 1u])
      offsets[unique++] = offsets[i];
  }
  lot->payload_offset_count = unique;
  size_t span_count = lot->payload_offset_count - 1u;
  lot_span_meta *meta = NULL;
  if (span_count) {
    meta = calloc(span_count, sizeof(*meta));
    status = meta ? lot_build_span_meta(lot, meta) : TOD_LOT_ERR_NOMEM;
  }
  if (status == TOD_LOT_OK && verified_stream) {
    if (span_count) {
      lot->verified_spans = malloc(span_count * sizeof(*lot->verified_spans));
      if (!lot->verified_spans)
        status = TOD_LOT_ERR_NOMEM;
    }
    if (status == TOD_LOT_OK)
      status = lot_verify_pass(fp, file_size, index_offset, index_raw, index_size,
                               trailer, expected_sha256, lot, meta, span_count);
  } else if (status == TOD_LOT_OK && expected_sha256 && lot->mem_buf && span_count) {
    lot_scan_scratch *scratch = malloc(sizeof(*scratch));
    if (!scratch) {
      status = TOD_LOT_ERR_NOMEM;
    } else {
      lot_pass_reader r = {.mem = lot->mem_buf, .file_size = file_size};
      for (size_t k = 0; k < span_count; ++k) {
        if (meta[k].is_raw)
          continue;
        r.pos = lot->payload_offsets[k];
        status = lot_pass_scan_blocks(&r, scratch, lot->payload_offsets[k + 1u] - r.pos,
                                      meta[k].target_size, lot->info.encrypted,
                                      lot->info.initial_key);
        if (status != TOD_LOT_OK)
          break;
        if (r.pos - lot->payload_offsets[k] > TOD_LOT_MAX_RAW_BYTES) {
          status = TOD_LOT_ERR_LIMIT;
          break;
        }
      }
      free(scratch);
    }
  }
  free(meta);
  if (status != TOD_LOT_OK)
    goto done;
  if (fp) {
    lot->io_lock = tod_mutex_create();
    if (!lot->io_lock) {
      status = TOD_LOT_ERR_NOMEM;
      goto done;
    }
    lot->fp = fp;
    fp = NULL;
  }

done:
  lot_dir_list_free(&dirs);
  if (fp)
    fclose(fp);
  free(stream);
  if (!lot->mem_buf)
    free(index_raw);
  if (status == TOD_LOT_OK)
    *out_lot = lot;
  else
    tod_lot_close(lot);
  return status;
}

tod_lot_status tod_lot_read_entry(const tod_lot *lot, const tod_lot_entry *entry,
                                 size_t max_bytes, uint8_t **out_buf,
                                 size_t *out_size)
{
  if (out_buf)
    *out_buf = NULL;
  if (out_size)
    *out_size = 0;
  if (!lot || !entry || !out_buf || !out_size)
    return TOD_LOT_ERR_ARG;
  if (entry->flags & (TOD_LOT_FLAG_DELETED | TOD_LOT_FLAG_NO_PAYLOAD))
    return TOD_LOT_ERR_NOT_FOUND;
  bool raw = (entry->flags & TOD_LOT_FLAG_RAW) != 0;
  size_t hard_max = raw ? TOD_LOT_MAX_RAW_BYTES : TOD_LOT_MAX_DECOMP_BYTES;
  if (max_bytes > hard_max)
    max_bytes = hard_max;
  if (entry->size > max_bytes || (uint64_t)entry->size + 1u > SIZE_MAX)
    return TOD_LOT_ERR_LIMIT;

  if ((uint64_t)entry->offset > lot->info.index_offset ||
      (raw && (uint64_t)entry->offset + entry->size > lot->info.index_offset))
    return TOD_LOT_ERR_FORMAT;

  if (raw && !entry->size) {
    *out_buf = calloc(1, 1);
    return *out_buf ? TOD_LOT_OK : TOD_LOT_ERR_NOMEM;
  }

  uint64_t offset = entry->offset;
  uint64_t payload_end;
  size_t idx;
  if (!lot_find_payload_end(lot, offset, &payload_end, &idx))
    return TOD_LOT_ERR_FORMAT;
  uint64_t avail = payload_end - offset;
  if (avail > SIZE_MAX)
    return TOD_LOT_ERR_LIMIT;
  if (raw && offset + entry->size > payload_end)
    return TOD_LOT_ERR_FORMAT;

  size_t size = entry->size;
  uint8_t *buf = malloc(size + 1);
  if (!buf)
    return TOD_LOT_ERR_NOMEM;

  tod_lot_status status = TOD_LOT_OK;
  FILE *fp = NULL;
  const uint8_t *src = NULL;
  uint8_t *wire_buf = NULL;
  if (lot->verified_spans) {
    const lot_verified_span *span = &lot->verified_spans[idx];
    if (span->wire_len > SIZE_MAX || span->wire_len > TOD_LOT_MAX_RAW_BYTES) {
      free(buf);
      return TOD_LOT_ERR_LIMIT;
    }
    if (raw && size != span->wire_len) {
      free(buf);
      return TOD_LOT_ERR_FORMAT;
    }

    size_t wire_len = (size_t)span->wire_len;
    wire_buf = raw ? buf : malloc(wire_len);
    if (!wire_buf) {
      free(buf);
      return TOD_LOT_ERR_NOMEM;
    }
    if (!tod_mutex_lock(lot->io_lock)) {
      status = TOD_LOT_ERR_IO;
    } else {
      clearerr(lot->fp);
      int seek_status = fseek(lot->fp, (long)offset, SEEK_SET);
      size_t bytes_read = seek_status == 0
                              ? fread(wire_buf, 1, wire_len, lot->fp) : 0;
      int read_err = seek_status == 0 ? ferror(lot->fp) : 0;
      tod_mutex_unlock(lot->io_lock);

      if (seek_status != 0 || read_err) {
        status = TOD_LOT_ERR_IO;
      } else if (bytes_read != wire_len) {
        status = TOD_LOT_ERR_SHA256;
      } else {
        uint8_t actual[32];
        tod_sha256_bytes(wire_buf, wire_len, actual);
        if (!tod_sha256_eq(actual, span->sha256))
          status = TOD_LOT_ERR_SHA256;
      }
    }
    src = wire_buf;
    avail = wire_len;
  } else if (lot->mem_buf) {
    src = lot->mem_buf + offset;
  } else {
    if (!tod_mutex_lock(lot->io_lock)) {
      free(buf);
      return TOD_LOT_ERR_IO;
    }
    fp = lot->fp;
    clearerr(fp);
    if (fseek(fp, (long)offset, SEEK_SET) != 0)
      status = TOD_LOT_ERR_IO;
  }

  if (status == TOD_LOT_OK && raw) {
    if (src) {
      if (src != buf)
        memcpy(buf, src, size);
    } else {
      size_t bytes_read = fread(buf, 1, size, fp);
      if (ferror(fp))
        status = TOD_LOT_ERR_IO;
      else if (bytes_read != size)
        status = TOD_LOT_ERR_CORRUPT_DATA;
    }
  } else if (status == TOD_LOT_OK) {
    lot_block_stream *stream = calloc(1, sizeof(*stream));
    if (!stream) {
      status = TOD_LOT_ERR_NOMEM;
    } else {
      lot_stream_init(stream, src, fp, (size_t)avail, size, lot->info.encrypted,
                      lot->info.initial_key);
      lot_index_read(stream, buf, size);
      status = stream->status;
      if (status == TOD_LOT_OK)
        status = lot_stream_finish(stream, true);
      free(stream);
    }
  }
  if (fp)
    tod_mutex_unlock(lot->io_lock);
  if (wire_buf != buf)
    free(wire_buf);
  if (status != TOD_LOT_OK) {
    free(buf);
    return status;
  }
  buf[size] = 0;
  *out_buf = buf;
  *out_size = size;
  return TOD_LOT_OK;
}
