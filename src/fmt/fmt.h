/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef TOD_FMT_H
#define TOD_FMT_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "vfs/vfs.h"

/* Component id as listed in ARCHITECTURE.md / tod_components(). */
const char *tod_fmt_component(void);

typedef enum tod_fmt_kind {
  TOD_FMT_UNKNOWN = 0,
  TOD_FMT_SPR8_V31,
  TOD_FMT_WAV,
  TOD_FMT_BINK,
  TOD_FMT_MP3,
  TOD_FMT_XML_BIN,
  TOD_FMT_XML,
  TOD_FMT_SETA_CFG
} tod_fmt_kind;

tod_fmt_kind tod_fmt_probe(const void *data, size_t len);
const char *tod_fmt_kind_name(tod_fmt_kind kind);

#define TOD_FMT_CFG_MAX_ENTRIES 512u
#define TOD_FMT_CFG_MAX_KEY 64u
#define TOD_FMT_CFG_MAX_VAL 256u
#define TOD_FMT_CFG_MAX_FILE_BYTES (1024u * 1024u)

typedef struct tod_fmt_cfg_entry {
  char key[TOD_FMT_CFG_MAX_KEY];
  char value[TOD_FMT_CFG_MAX_VAL];
} tod_fmt_cfg_entry;

typedef struct tod_fmt_cfg {
  tod_fmt_cfg_entry *entries;
  size_t count;
  size_t capacity;
  uint16_t *slots; /* Entry index plus one, zero means empty. */
  size_t slot_count;
  uint64_t hash_k0;
  uint64_t hash_k1;
  bool hash_ready;
} tod_fmt_cfg;

void tod_fmt_cfg_init(tod_fmt_cfg *cfg);
void tod_fmt_cfg_free(tod_fmt_cfg *cfg);
/* Initialize before parsing or loading. Requires valid CFG syntax and at least one seta entry; failure leaves previous entries valid. */
bool tod_fmt_cfg_parse(tod_fmt_cfg *cfg, const uint8_t *data, size_t len);
bool tod_fmt_cfg_load_vfs(tod_fmt_cfg *cfg, const tod_vfs *vfs, const char *path);
const char *tod_fmt_cfg_get(const tod_fmt_cfg *cfg, const char *key);

#endif
