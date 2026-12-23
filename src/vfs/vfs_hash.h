/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef TOD_VFS_HASH_H
#define TOD_VFS_HASH_H

#include <stdint.h>
#include <stddef.h>
#include "platform/platform.h"
#include <stdbool.h>
#include <string.h>

typedef struct tod_vfs_hash_key {
  uint64_t k0;
  uint64_t k1;
} tod_vfs_hash_key;

typedef struct tod_vfs_hash_ctx {
  uint64_t v0;
  uint64_t v1;
  uint64_t v2;
  uint64_t v3;
  uint64_t block;
  size_t len;
} tod_vfs_hash_ctx;

static inline bool tod_vfs_hash_key_init(tod_vfs_hash_key *key)
{
  if (!key)
    return false;
  uint64_t entropy[2] = {0, 0};
  if (!tod_platform_random_bytes(entropy, sizeof(entropy))) {
    key->k0 = 0;
    key->k1 = 0;
    return false;
  }
  key->k0 = entropy[0];
  key->k1 = entropy[1];
  return true;
}

static inline unsigned char tod_vfs_normalize_path_byte(unsigned char byte)
{
  if (byte >= 0x41u && byte <= 0x5au)
    return (unsigned char)(byte + 0x20u);
  return byte == '\\' ? '/' : byte;
}

static inline uint64_t tod_vfs_rotate_left(uint64_t value, unsigned int shift)
{
  return (value << shift) | (value >> (64u - shift));
}

static inline void tod_vfs_sip_round(uint64_t *v0, uint64_t *v1,
                                    uint64_t *v2, uint64_t *v3)
{
  *v0 += *v1;
  *v1 = tod_vfs_rotate_left(*v1, 13) ^ *v0;
  *v0 = tod_vfs_rotate_left(*v0, 32);
  *v2 += *v3;
  *v3 = tod_vfs_rotate_left(*v3, 16) ^ *v2;
  *v0 += *v3;
  *v3 = tod_vfs_rotate_left(*v3, 21) ^ *v0;
  *v2 += *v1;
  *v1 = tod_vfs_rotate_left(*v1, 17) ^ *v2;
  *v2 = tod_vfs_rotate_left(*v2, 32);
}

static inline void tod_vfs_hash_init(tod_vfs_hash_ctx *ctx,
                                     const tod_vfs_hash_key *key)
{
  *ctx = (tod_vfs_hash_ctx){
    .v0 = key->k0 ^ UINT64_C(0x736f6d6570736575),
    .v1 = key->k1 ^ UINT64_C(0x646f72616e646f6d),
    .v2 = key->k0 ^ UINT64_C(0x6c7967656e657261),
    .v3 = key->k1 ^ UINT64_C(0x7465646279746573)
  };
}

static inline void tod_vfs_hash_update_byte(tod_vfs_hash_ctx *ctx,
                                            unsigned char raw_byte)
{
  uint64_t byte = tod_vfs_normalize_path_byte(raw_byte);
  ctx->block |= byte << ((ctx->len & 7u) * 8u);
  ++ctx->len;
  if ((ctx->len & 7u) == 0) {
    ctx->v3 ^= ctx->block;
    tod_vfs_sip_round(&ctx->v0, &ctx->v1, &ctx->v2, &ctx->v3);
    tod_vfs_sip_round(&ctx->v0, &ctx->v1, &ctx->v2, &ctx->v3);
    ctx->v0 ^= ctx->block;
    ctx->block = 0;
  }
}

static inline uint64_t tod_vfs_hash_finish(const tod_vfs_hash_ctx *ctx)
{
  uint64_t v0 = ctx->v0;
  uint64_t v1 = ctx->v1;
  uint64_t v2 = ctx->v2;
  uint64_t v3 = ctx->v3;
  uint64_t block = ctx->block | ((uint64_t)(ctx->len & 0xffu) << 56);
  v3 ^= block;
  tod_vfs_sip_round(&v0, &v1, &v2, &v3);
  tod_vfs_sip_round(&v0, &v1, &v2, &v3);
  v0 ^= block;
  v2 ^= 0xffu;
  for (unsigned int i = 0; i < 4; ++i)
    tod_vfs_sip_round(&v0, &v1, &v2, &v3);
  return v0 ^ v1 ^ v2 ^ v3;
}

static inline uint64_t tod_vfs_hash_path_n(const tod_vfs_hash_key *key,
                                           const char *path, size_t path_len)
{
  tod_vfs_hash_ctx ctx;
  tod_vfs_hash_init(&ctx, key);
  for (size_t i = 0; i < path_len; ++i)
    tod_vfs_hash_update_byte(&ctx, (unsigned char)path[i]);
  return tod_vfs_hash_finish(&ctx);
}

static inline uint64_t tod_vfs_hash_path(const tod_vfs_hash_key *key,
                                         const char *path)
{
  while (*path == '/' || *path == '\\')
    ++path;
  return tod_vfs_hash_path_n(key, path, strlen(path));
}

#endif
