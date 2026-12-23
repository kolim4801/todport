#ifndef TOD_CORE_SHA256_H
#define TOD_CORE_SHA256_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

typedef struct tod_sha256_ctx {
    uint32_t state[8];
    uint64_t total_bytes;
    uint8_t buffer[64];
} tod_sha256_ctx;

/* Start a new FIPS 180-4 SHA-256 digest. */
void tod_sha256_init(tod_sha256_ctx *ctx);

/* Append bytes. Data may be NULL if len is zero. SHA-256 messages must
 * contain fewer than 2^61 bytes. */
void tod_sha256_update(tod_sha256_ctx *ctx, const void *data, size_t len);

/* Write the digest. Reinitialize the context before using it again. */
void tod_sha256_final(tod_sha256_ctx *ctx, uint8_t out[32]);

/* Hash a byte buffer in one call. Data may be NULL if len is zero. */
void tod_sha256_bytes(const void *data, size_t len, uint8_t out[32]);

/* Write 64 lowercase hexadecimal digits followed by a NUL. */
void tod_sha256_to_hex(const uint8_t digest[32], char out_hex[65]);

/* Parse exactly 64 hexadecimal digits, in either case, followed by a NUL.
 * On failure, leave out_digest untouched. */
bool tod_sha256_parse_hex(const char *hex, uint8_t out_digest[32]);

/* Compare all 32 bytes without an early exit on a mismatch. */
bool tod_sha256_eq(const uint8_t a[32], const uint8_t b[32]);

/* Seek to the start and hash through EOF. Leave the stream open. */
bool tod_sha256_stream(FILE *fp, uint8_t out[32]);

#endif
