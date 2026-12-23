#include "sha256.h"

#include <stdio.h>
#include <string.h>

static const uint32_t round_constants[64] = {
    0x428a2f98u, 0x71374491u, 0xb5c0fbcfu, 0xe9b5dba5u,
    0x3956c25bu, 0x59f111f1u, 0x923f82a4u, 0xab1c5ed5u,
    0xd807aa98u, 0x12835b01u, 0x243185beu, 0x550c7dc3u,
    0x72be5d74u, 0x80deb1feu, 0x9bdc06a7u, 0xc19bf174u,
    0xe49b69c1u, 0xefbe4786u, 0x0fc19dc6u, 0x240ca1ccu,
    0x2de92c6fu, 0x4a7484aau, 0x5cb0a9dcu, 0x76f988dau,
    0x983e5152u, 0xa831c66du, 0xb00327c8u, 0xbf597fc7u,
    0xc6e00bf3u, 0xd5a79147u, 0x06ca6351u, 0x14292967u,
    0x27b70a85u, 0x2e1b2138u, 0x4d2c6dfcu, 0x53380d13u,
    0x650a7354u, 0x766a0abbu, 0x81c2c92eu, 0x92722c85u,
    0xa2bfe8a1u, 0xa81a664bu, 0xc24b8b70u, 0xc76c51a3u,
    0xd192e819u, 0xd6990624u, 0xf40e3585u, 0x106aa070u,
    0x19a4c116u, 0x1e376c08u, 0x2748774cu, 0x34b0bcb5u,
    0x391c0cb3u, 0x4ed8aa4au, 0x5b9cca4fu, 0x682e6ff3u,
    0x748f82eeu, 0x78a5636fu, 0x84c87814u, 0x8cc70208u,
    0x90befffau, 0xa4506cebu, 0xbef9a3f7u, 0xc67178f2u
};

static uint32_t rotate_right(uint32_t word, unsigned int count)
{
    return (word >> count) | (word << (32u - count));
}

static uint32_t load_be32(const uint8_t bytes[4])
{
    return ((uint32_t)bytes[0] << 24) | ((uint32_t)bytes[1] << 16) |
           ((uint32_t)bytes[2] << 8) | (uint32_t)bytes[3];
}

static void store_be32(uint8_t bytes[4], uint32_t word)
{
    bytes[0] = (uint8_t)(word >> 24);
    bytes[1] = (uint8_t)(word >> 16);
    bytes[2] = (uint8_t)(word >> 8);
    bytes[3] = (uint8_t)word;
}

static void compress(tod_sha256_ctx *ctx, const uint8_t block[64])
{
    uint32_t schedule[64];

    for (size_t i = 0; i < 16; ++i) {
        schedule[i] = load_be32(block + 4 * i);
    }
    for (size_t i = 16; i < 64; ++i) {
        uint32_t x = schedule[i - 15];
        uint32_t y = schedule[i - 2];
        uint32_t sigma0 = rotate_right(x, 7) ^ rotate_right(x, 18) ^ (x >> 3);
        uint32_t sigma1 = rotate_right(y, 17) ^ rotate_right(y, 19) ^ (y >> 10);
        schedule[i] = schedule[i - 16] + sigma0 + schedule[i - 7] + sigma1;
    }

    uint32_t a = ctx->state[0];
    uint32_t b = ctx->state[1];
    uint32_t c = ctx->state[2];
    uint32_t d = ctx->state[3];
    uint32_t e = ctx->state[4];
    uint32_t f = ctx->state[5];
    uint32_t g = ctx->state[6];
    uint32_t h = ctx->state[7];

    for (size_t i = 0; i < 64; ++i) {
        uint32_t sum1 = rotate_right(e, 6) ^ rotate_right(e, 11) ^ rotate_right(e, 25);
        uint32_t choice = (e & f) ^ (~e & g);
        uint32_t temp1 = h + sum1 + choice + round_constants[i] + schedule[i];
        uint32_t sum0 = rotate_right(a, 2) ^ rotate_right(a, 13) ^ rotate_right(a, 22);
        uint32_t majority = (a & b) ^ (a & c) ^ (b & c);
        uint32_t temp2 = sum0 + majority;

        h = g;
        g = f;
        f = e;
        e = d + temp1;
        d = c;
        c = b;
        b = a;
        a = temp1 + temp2;
    }

    ctx->state[0] += a;
    ctx->state[1] += b;
    ctx->state[2] += c;
    ctx->state[3] += d;
    ctx->state[4] += e;
    ctx->state[5] += f;
    ctx->state[6] += g;
    ctx->state[7] += h;
}

void tod_sha256_init(tod_sha256_ctx *ctx)
{
    *ctx = (tod_sha256_ctx){
        .state = {
            0x6a09e667u, 0xbb67ae85u, 0x3c6ef372u, 0xa54ff53au,
            0x510e527fu, 0x9b05688cu, 0x1f83d9abu, 0x5be0cd19u
        }
    };
}

void tod_sha256_update(tod_sha256_ctx *ctx, const void *data, size_t len)
{
    if (len == 0) {
        return;
    }

    const uint8_t *bytes = data;
    size_t used = (size_t)(ctx->total_bytes % sizeof ctx->buffer);
    ctx->total_bytes += (uint64_t)len;

    if (used != 0) {
        size_t available = sizeof ctx->buffer - used;
        if (len < available) {
            memcpy(ctx->buffer + used, bytes, len);
            return;
        }
        memcpy(ctx->buffer + used, bytes, available);
        compress(ctx, ctx->buffer);
        bytes += available;
        len -= available;
    }

    while (len >= sizeof ctx->buffer) {
        compress(ctx, bytes);
        bytes += sizeof ctx->buffer;
        len -= sizeof ctx->buffer;
    }
    if (len != 0) {
        memcpy(ctx->buffer, bytes, len);
    }
}

void tod_sha256_final(tod_sha256_ctx *ctx, uint8_t out[32])
{
    size_t used = (size_t)(ctx->total_bytes % sizeof ctx->buffer);
    const size_t length_offset = sizeof ctx->buffer - 8;
    /* The shift discards (uint32_t)(total_bytes >> 61), which is zero
     * for messages within the FIPS 180-4 length limit. */
    uint64_t bit_length = ctx->total_bytes << 3;

    ctx->buffer[used++] = 0x80u;
    if (used > length_offset) {
        memset(ctx->buffer + used, 0, sizeof ctx->buffer - used);
        compress(ctx, ctx->buffer);
        used = 0;
    }
    memset(ctx->buffer + used, 0, length_offset - used);
    store_be32(ctx->buffer + length_offset, (uint32_t)(bit_length >> 32));
    store_be32(ctx->buffer + length_offset + 4, (uint32_t)bit_length);
    compress(ctx, ctx->buffer);

    for (size_t i = 0; i < 8; ++i) {
        store_be32(out + 4 * i, ctx->state[i]);
    }
}

void tod_sha256_bytes(const void *data, size_t len, uint8_t out[32])
{
    tod_sha256_ctx ctx;
    tod_sha256_init(&ctx);
    tod_sha256_update(&ctx, data, len);
    tod_sha256_final(&ctx, out);
}

static const char hex_lower[] = "0123456789abcdef";

void tod_sha256_to_hex(const uint8_t digest[32], char out_hex[65])
{
    for (size_t i = 0; i < 32; ++i) {
        out_hex[2 * i] = hex_lower[digest[i] >> 4];
        out_hex[2 * i + 1] = hex_lower[digest[i] & 0x0fu];
    }
    out_hex[64] = '\0';
}

static int hex_value(char digit)
{
    static const char hex_upper[] = "ABCDEF";
    if (digit == '\0') {
        return -1;
    }

    const char *match = strchr(hex_lower, digit);
    if (match != NULL) {
        return (int)(match - hex_lower);
    }
    match = strchr(hex_upper, digit);
    return match != NULL ? 10 + (int)(match - hex_upper) : -1;
}

bool tod_sha256_parse_hex(const char *hex, uint8_t out_digest[32])
{
    uint8_t digest[32];
    if (hex == NULL || out_digest == NULL) {
        return false;
    }

    for (size_t i = 0; i < sizeof digest; ++i) {
        int high = hex_value(hex[2 * i]);
        if (high < 0) {
            return false;
        }
        int low = hex_value(hex[2 * i + 1]);
        if (low < 0) {
            return false;
        }
        digest[i] = (uint8_t)((high << 4) | low);
    }
    if (hex[64] != '\0') {
        return false;
    }

    memcpy(out_digest, digest, sizeof digest);
    return true;
}

bool tod_sha256_eq(const uint8_t a[32], const uint8_t b[32])
{
    unsigned int diff = 0;
    for (size_t i = 0; i < 32; ++i) {
        diff |= a[i] ^ b[i];
    }
    return diff == 0;
}

bool tod_sha256_stream(FILE *fp, uint8_t out[32])
{
    if (!fp || !out || fseek(fp, 0, SEEK_SET) != 0) {
        return false;
    }

    tod_sha256_ctx ctx;
    uint8_t chunk[16 * 1024];
    size_t count;

    tod_sha256_init(&ctx);
    while ((count = fread(chunk, 1, sizeof chunk, fp)) != 0) {
        tod_sha256_update(&ctx, chunk, count);
    }
    if (ferror(fp)) {
        return false;
    }

    tod_sha256_final(&ctx, out);
    return true;
}
