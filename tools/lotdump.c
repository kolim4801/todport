/*
 * lotdump.c — clean-room .LOT container inspector for the Throne of Darkness
 * L1-FMT slice (MASTER-PLAN §8). All structure knowledge below was derived
 * exclusively from hex inspection of the owner's installed copy (OWN-1);
 * no third-party tool source was consulted (research-notes S15 stayed closed).
 *
 * Evidence so far (see docs/formats/lot.md):
 *   - trailer: last 4 bytes = u32le V, index region sits in the last V bytes
 *   - index header: u32le 1 | magic ce fa ef be | u32le entry count
 *   - entry names are mostly plaintext inside the index stream
 *   - payload streams (and some index fields) use an unknown LZ-style codec
 *     (long ASCII literal runs, short binary token bursts) — brute-force lab
 *     below tries classic LZSS variants at every bit/byte alignment.
 *
 * Build: cc -O2 -Wall -Wextra -o lotdump lotdump.c
 * Usage: lotdump <file.lot> [--strings] [--lab N] [--raw off len]
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>

static uint8_t *slurp(const char *p, size_t *n) {
    FILE *f = fopen(p, "rb");
    if (!f) { perror(p); return NULL; }
    fseek(f, 0, SEEK_END); long sz = ftell(f); fseek(f, 0, SEEK_SET);
    if (sz < 0) { fclose(f); return NULL; }
    uint8_t *b = malloc((size_t)sz ? (size_t)sz : 1);
    if (!b || fread(b, 1, (size_t)sz, f) != (size_t)sz) { fclose(f); free(b); return NULL; }
    fclose(f); *n = (size_t)sz; return b;
}

static uint32_t rd32(const uint8_t *p) {
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

/* score: ratio of printable ASCII + bonus for known config keywords */
static double score(const uint8_t *o, size_t n) {
    static const char *kw[] = { "seta ", "Runtime", "variables", "SERVER_PORT",
                                "FrameRate", ".s8", ".bik", ".mp3", ".lot", NULL };
    if (!n) return 0;
    size_t pr = 0;
    for (size_t i = 0; i < n; i++)
        if ((o[i] >= 0x20 && o[i] < 0x7f) || o[i] == '\n' || o[i] == '\r' || o[i] == '\t') pr++;
    double s = (double)pr / (double)n;
    for (int k = 0; kw[k]; k++)
        if (memmem(o, n, kw[k], strlen(kw[k]))) s += 0.25;
    return s;
}

/* classic LZSS: flag byte, 8 items; try bit order, window bits, len bias */
struct lzss_cfg { const char *name; int msb; int wbits; int lbias; };

static size_t lzss(const uint8_t *in, size_t n, uint8_t *out, size_t cap,
                   const struct lzss_cfg *c) {
    size_t ip = 0, op = 0;
    unsigned flags = 0; int nb = 0;
    const size_t wmask = (size_t)(1u << c->wbits) - 1;
    while (ip < n && op < cap) {
        if (!nb) { if (ip >= n) break; flags = in[ip++]; nb = 8; }
        int bit;
        if (c->msb) { bit = (int)(flags >> 7) & 1; flags <<= 1; }
        else        { bit = flags & 1; flags >>= 1; }
        nb--;
        if (bit) { /* literal */
            if (ip >= n) break;
            out[op++] = in[ip++];
        } else if (ip + 2 <= n) { /* match: hi len nibble, lo window */
            unsigned t1 = in[ip], t2 = in[ip + 1]; ip += 2;
            size_t len = ((t1 >> 4) & 0xf) + (unsigned)c->lbias;
            size_t dist = (((size_t)(t1 & 0xf) << 8) | t2) & wmask;
            if (!dist) dist = wmask + 1;
            if (dist > op) break; /* pre-window ref: not decodable mid-stream */
            for (size_t k = 0; k < len && op < cap; k++) {
                out[op] = out[op - dist]; op++;
            }
        } else break;
    }
    return op;
}

static void lab(const uint8_t *b, size_t n, size_t off, size_t len) {
    static const struct lzss_cfg cfgs[] = {
        { "lsb w12 b2", 0, 12, 2 }, { "msb w12 b2", 1, 12, 2 },
        { "lsb w12 b3", 0, 12, 3 }, { "msb w12 b3", 1, 12, 3 },
        { "lsb w11 b3", 0, 11, 3 }, { "msb w11 b3", 1, 11, 3 },
        { "lsb w13 b3", 0, 13, 3 }, { "msb w13 b3", 1, 13, 3 },
        { "lsb w12 b1", 0, 12, 1 }, { "msb w12 b1", 1, 12, 1 },
    };
    if (off + len > n) len = n - off;
    if (len < 8) { printf("[lab] range < 8 bytes, skipped\n"); return; }
    const uint8_t *in = b + off;
    printf("[lab] identity score of raw range: %.3f\n", score(in, len));
    uint8_t *out = malloc(len * 16 + 64);
    if (!out) { fprintf(stderr, "[lab] out of memory\n"); return; }
    double best = -1; int bi = -1; size_t bl = 0;
    for (size_t ci = 0; ci < sizeof cfgs / sizeof cfgs[0]; ci++) {
        /* try every byte alignment for the flag stream start */
        for (size_t sk = 0; sk < 8; sk++) {
            size_t ol = lzss(in + sk, len - sk, out, len * 16, &cfgs[ci]);
            double s = score(out, ol);
            if (s > best) { best = s; bi = (int)ci; bl = ol; }
            if (s > 1.0) {
                printf("[lab] HIT %.3f %s skip=%zu out=%zu:\n", s, cfgs[ci].name, sk, ol);
                for (size_t i = 0; i < ol && i < 300; i++)
                    putchar((out[i] >= 0x20 && out[i] < 0x7f) || out[i] == '\n' || out[i] == '\r' ? out[i] : '.');
                putchar('\n');
            }
        }
    }
    printf("[lab] best %.3f cfg=%s len=%zu\n", best, bi >= 0 ? cfgs[bi].name : "?", bl);
    if (bi >= 0 && best > 0.55) {
        size_t ol = 0;
        for (size_t sk = 0; sk < 8; sk++) {
            ol = lzss(in + sk, len - sk, out, len * 16, &cfgs[bi]);
            if (score(out, ol) == best) break;
        }
        printf("[lab] best output preview:\n");
        for (size_t i = 0; i < ol && i < 400; i++)
            putchar((out[i] >= 0x20 && out[i] < 0x7f) || out[i] == '\n' || out[i] == '\r' ? out[i] : '.');
        putchar('\n');
    }
    free(out);
}

int main(int argc, char **argv) {
    if (argc < 2) { fprintf(stderr, "usage: %s <file.lot> [--strings] [--lab N] [--raw off len]\n", argv[0]); return 2; }
    size_t n; uint8_t *b = slurp(argv[1], &n);
    if (!b) return 1;
    if (n < 8) { fprintf(stderr, "file too small (%zu bytes)\n", n); free(b); return 1; }
    printf("file %s size %zu (0x%zx)\n", argv[1], n, n);

    /* trailer */
    uint32_t V = rd32(b + n - 4);
    if ((uint64_t)V + 8 > n) { fprintf(stderr, "trailer V=%u exceeds file size\n", V); free(b); return 1; }
    printf("trailer u32le V = %u (0x%x); implied index start = %zu (0x%zx)\n",
           V, V, n - 4 - V, n - 4 - V);

    /* magic scan in the whole trailer region (lo >= 4 keeps rd32(i-4) in bounds) */
    size_t is = n - 4 - V;
    size_t lo = is > 64 ? is - 64 : 0;
    if (lo < 4) lo = 4;
    for (size_t i = lo; i + 4 <= n - 4; i++)
        if (b[i] == 0xce && b[i+1] == 0xfa && b[i+2] == 0xef && b[i+3] == 0xbe)
            printf("magic ce fa ef be at 0x%zx (delta %+zd from V-start, u32 before=0x%x, u32 after=0x%x)\n",
                   i, (ssize_t)(i - is), rd32(b + i - 4), rd32(b + i + 4));

    /* index head dump around first magic */
    for (size_t i = lo; i + 4 <= n - 4; i++)
        if (b[i] == 0xce && b[i+1] == 0xfa && b[i+2] == 0xef && b[i+3] == 0xbe) {
            size_t st = i - 4;
            printf("index head @0x%zx (assumed u32=0x%x, magic, then):\n", st, rd32(b + st));
            for (size_t j = st; j < st + 128 && j < n; j += 16) {
                printf("%08zx  ", j);
                for (size_t k = 0; k < 16 && j + k < n; k++) printf("%02x ", b[j+k]);
                printf(" |");
                for (size_t k = 0; k < 16 && j + k < n; k++)
                    putchar(b[j+k] >= 0x20 && b[j+k] < 0x7f ? b[j+k] : '.');
                printf("|\n");
            }
            break;
        }

    for (int a = 2; a < argc; a++) {
        if (!strcmp(argv[a], "--strings") && V + 4 <= n) {
            /* printable census inside the trailer index region */
            size_t start = n - 4 - V;
            printf("[strings] index region 0x%zx..0x%zx:\n", start, n - 4);
            size_t run = 0, rs = 0;
            for (size_t i = start; i < n - 4; i++) {
                int pr = b[i] >= 0x20 && b[i] < 0x7f;
                if (pr) { if (!run) rs = i; run++; }
                else { if (run >= 4) printf("  0x%08zx len=%zu \"%.*s\"\n", rs, run, (int)run, b + rs); run = 0; }
            }
            if (run >= 4) printf("  0x%08zx len=%zu \"%.*s\"\n", rs, run, (int)run, b + rs);
        } else if (!strcmp(argv[a], "--lab") && a + 1 < argc) {
            size_t len = (size_t)strtoul(argv[++a], NULL, 0);
            lab(b, n, 0, len);
        } else if (!strcmp(argv[a], "--raw") && a + 2 < argc) {
            size_t off = (size_t)strtoul(argv[++a], NULL, 0);
            size_t len = (size_t)strtoul(argv[++a], NULL, 0);
            if (off + len > n) len = n - off;
            for (size_t j = off; j < off + len; j += 16) {
                printf("%08zx  ", j);
                for (size_t k = 0; k < 16 && j + k < off + len; k++) printf("%02x ", b[j+k]);
                printf(" |");
                for (size_t k = 0; k < 16 && j + k < off + len; k++)
                    putchar(b[j+k] >= 0x20 && b[j+k] < 0x7f ? b[j+k] : '.');
                printf("|\n");
            }
        }
    }
    free(b);
    return 0;
}
