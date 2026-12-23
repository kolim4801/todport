/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef TOD_LOT_H
#define TOD_LOT_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define TOD_LOT_FLAG_RAW 0x1u
#define TOD_LOT_FLAG_DELETED 0x2u
#define TOD_LOT_FLAG_NO_PAYLOAD 0x4u

#define TOD_LOT_MAX_DECOMP_BYTES (64u * 1024u * 1024u)
#define TOD_LOT_MAX_RAW_BYTES (256u * 1024u * 1024u)
#define TOD_LOT_MAX_VERIFIED_BYTES (64u * 1024u * 1024u)
#define TOD_LOT_MAX_DIR_DEPTH 64u

typedef enum tod_lot_status {
  TOD_LOT_OK,
  TOD_LOT_ERR_ARG,
  TOD_LOT_ERR_IO,
  TOD_LOT_ERR_FORMAT,
  TOD_LOT_ERR_UNSUPPORTED_CODEC,
  TOD_LOT_ERR_CORRUPT_DATA,
  TOD_LOT_ERR_PATH,
  TOD_LOT_ERR_DUP_PATH,
  TOD_LOT_ERR_LIMIT,
  TOD_LOT_ERR_NOT_FOUND,
  TOD_LOT_ERR_NOMEM,
  TOD_LOT_ERR_SHA256
} tod_lot_status;

typedef struct tod_lot_info {
  uint64_t file_size;
  uint32_t index_size;
  uint64_t index_offset;
  uint32_t version;
  uint32_t archive_flags;
  bool encrypted;
  uint32_t initial_key;
  size_t entry_count;
} tod_lot_info;

typedef struct tod_lot_entry {
  const char *path;
  uint32_t size;
  uint32_t offset;
  uint32_t flags;
} tod_lot_entry;

typedef struct tod_lot tod_lot;

tod_lot_status tod_lot_open(const char *path, tod_lot **out_lot);
/* Verified archives up to TOD_LOT_MAX_VERIFIED_BYTES are snapshotted into
 * immutable memory. Larger verified archives up to 2 GiB authenticate the
 * full file before parsing and each payload span with SHA-256 on every read. */
tod_lot_status tod_lot_open_verified(const char *path,
                                     const uint8_t expected_sha256[32],
                                     tod_lot **out_lot);
void tod_lot_close(tod_lot *lot);
const char *tod_lot_status_str(tod_lot_status status);
bool tod_lot_info_get(const tod_lot *lot, tod_lot_info *out_info);
size_t tod_lot_count(const tod_lot *lot);

/* Entry pointers and paths are valid until the archive is closed. */
bool tod_lot_entry_at(const tod_lot *lot, size_t index, tod_lot_entry *out_entry);
const tod_lot_entry *tod_lot_find(const tod_lot *lot, const char *path);

/* Pass an entry from this archive. On success, free(*out_buf) releases the
 * buffer. The byte following its *out_size payload bytes is zero. */
tod_lot_status tod_lot_read_entry(const tod_lot *lot, const tod_lot_entry *entry,
                                 size_t max_bytes, uint8_t **out_buf,
                                 size_t *out_size);

/* Decode an unencrypted LOT block stream from memory. Requires an immediate
 * 0x00 terminator with zero trailing wire bytes and total decoded length <=
 * max_bytes (capped at TOD_LOT_MAX_DECOMP_BYTES). On success, free(*out_buf)
 * releases the buffer and (*out_buf)[*out_size] == 0. */
tod_lot_status tod_lot_decode_block_stream(const uint8_t *src, size_t src_len,
                                           size_t max_bytes, uint8_t **out_buf,
                                           size_t *out_size);

/* O(blocks) zero-allocation, zero-decompression preflight for an unencrypted
 * LOT block stream. Returns true iff the wire buffer is an exact, cleanly
 * 0x00-terminated chain of type-1/type-4 blocks whose total decoded size
 * lies in [min_decomp, min(max_decomp, TOD_LOT_MAX_DECOMP_BYTES)]. */
bool tod_lot_probe_block_stream(const uint8_t *src, size_t src_len,
                                size_t min_decomp, size_t max_decomp,
                                size_t *out_total_decomp);

typedef struct tod_lot_stream tod_lot_stream;

tod_lot_status tod_lot_stream_open(const uint8_t *src, size_t src_len,
                                   size_t max_bytes, tod_lot_stream **out_stream);
tod_lot_status tod_lot_stream_read(tod_lot_stream *stream, uint8_t *out, size_t len);
/* Requires zero unconsumed decoded bytes, an immediate 0x00 terminator, and
 * zero trailing wire bytes. */
tod_lot_status tod_lot_stream_finish(tod_lot_stream *stream);
void tod_lot_stream_close(tod_lot_stream *stream);

#endif
