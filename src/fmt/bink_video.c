/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "fmt/bink_video.h"
#include "fmt/bink_video_tables.h"

#include <stdlib.h>
#include <string.h>
#if defined(__ARM_NEON) || defined(__aarch64__)
#include <arm_neon.h>
#elif defined(__SSE2__)
#include <emmintrin.h>
#endif

typedef struct {
    const uint8_t *data;
    size_t bit_pos, total_bits;
    bool error;
} Reader;

typedef struct { uint8_t sym, len; } Code;
typedef struct { const Code *lookup; uint8_t syms[16]; } Tree;
enum { TYPES, SUB_TYPES, COLORS, PATTERN, X_OFF, Y_OFF, INTRA_DC, INTER_DC, RUN, COUNT };

typedef struct {
    Tree tree;
    uint8_t *data;
    unsigned len, pos, end;
    bool done;
} Bundle;

struct tod_bink_video_dec {
    unsigned width, height, pw, ph, capacity;
    char revision;
    bool has_alpha, swap_planes, has_prev;
    uint8_t *cur[4], *prev[4];
    Code lookup[16][128];
    uint32_t intra_quant[16][64], inter_quant[16][64];
    Bundle bundles[10];
    Tree high[16];
    unsigned last;
};

typedef tod_bink_video_dec Decoder;

static unsigned peek(const Reader *br, unsigned n)
{
    size_t byte = br->bit_pos / 8;
    unsigned shift = br->bit_pos % 8;
    uint64_t word = 0;
    for (unsigned i = 0; i * 8 < shift + n; ++i)
        word |= (uint64_t)br->data[byte + i] << (8 * i);
    return (unsigned)((word >> shift) & ((UINT64_C(1) << n) - 1));
}

static unsigned get_bits(Reader *br, unsigned n)
{
    if (br->error || n > 32 || n > br->total_bits - br->bit_pos) {
        br->error = true;
        return 0;
    }
    unsigned v = peek(br, n);
    br->bit_pos += n;
    return v;
}

static void align32(Reader *br)
{
    get_bits(br, (32 - br->bit_pos % 32) % 32);
}

static unsigned get_huff(Reader *br, const Tree *tree)
{
    size_t left = br->total_bits - br->bit_pos;
    Code code = tree->lookup[peek(br, left < 7 ? (unsigned)left : 7)];
    if (!code.len || code.len > left) {
        br->error = true;
        return 0;
    }
    br->bit_pos += code.len;
    return tree->syms[code.sym];
}

static void read_tree(Reader *br, Decoder *d, Tree *tree)
{
    unsigned vlc = get_bits(br, 4);
    tree->lookup = d->lookup[vlc];
    uint8_t *s = tree->syms;
    for (unsigned i = 0; i < 16; ++i) s[i] = i;
    if (!vlc) return;
    if (get_bits(br, 1)) {
        unsigned count = get_bits(br, 3) + 1, used = 0;
        for (unsigned i = 0; i < count; ++i) {
            s[i] = get_bits(br, 4);
            if (used & (1u << s[i])) {
                br->error = true;
                return;
            }
            used |= 1u << s[i];
        }
        for (unsigned i = 0; i < 16; ++i)
            if (!(used & (1u << i))) s[count++] = i;
    } else {
        unsigned limit = 1u << get_bits(br, 2);
        for (unsigned size = 1; size <= limit; size *= 2) {
            uint8_t old[16];
            memcpy(old, s, 16);
            for (unsigned i = 0; i < 16; i += 2 * size) {
                unsigned l = i, r = i + size;
                for (unsigned j = i; j < i + 2 * size; ++j) {
                    bool right = l == i + size ||
                                 (r < i + 2 * size && get_bits(br, 1));
                    s[j] = old[right ? r++ : l++];
                }
            }
        }
    }
}

static unsigned length_bits(unsigned n)
{
    unsigned bits = 0;
    for (n += 511; n; n >>= 1) ++bits;
    return bits;
}

static void init_bundles(Decoder *d, Reader *br, bool chroma, unsigned bw)
{
    unsigned w = d->width >> chroma;
    unsigned pw8 = ((w < 8 ? 8 : w) + 7) & ~7u;
    for (unsigned i = 0; i < COUNT; ++i) {
        Bundle *b = &d->bundles[i];
        b->pos = b->end = 0;
        b->done = false;
        b->len = length_bits(pw8 / 8);
        if (i == SUB_TYPES) b->len = length_bits(pw8 / 16);
        if (i == PATTERN) b->len = length_bits(bw * 8);
        if (i == RUN) b->len = length_bits(bw * 48);
        if (i == COLORS) {
            b->len = length_bits(bw * 64);
            d->last = 0;
            for (int j = 0; j < 16; ++j) read_tree(br, d, &d->high[j]);
        }
        if (i != INTRA_DC && i != INTER_DC) read_tree(br, d, &b->tree);
    }
}

static int signed_value(Reader *br, int v)
{
    return v && get_bits(br, 1) ? -v : v;
}

static bool read_dc(Reader *br, uint8_t *data, unsigned count, bool inter)
{
    int v = get_bits(br, 11 - inter);
    if (inter) v = signed_value(br, v);
    unsigned bits = 0;
    for (unsigned i = 0; i < count; ++i) {
        if (i % 8 == 1) bits = get_bits(br, 4);
        if (bits) v += signed_value(br, get_bits(br, bits));
        if (v < INT16_MIN || v > INT16_MAX || br->error) return false;
        int16_t dc = (int16_t)v;
        memcpy(data + 2 * i, &dc, sizeof(dc));
    }
    return true;
}

static bool refill(Decoder *d, Reader *br, unsigned id)
{
    Bundle *b = &d->bundles[id];
    if (b->done || b->pos < b->end) return true;
    unsigned count = get_bits(br, b->len);
    if (!count) {
        b->done = true;
        return !br->error;
    }
    bool dc = id == INTRA_DC || id == INTER_DC;
    unsigned bytes = count * (dc ? 2 : 1);
    if (bytes > d->capacity - b->end) return false;
    uint8_t *p = b->data + b->end;
    b->end += bytes;
    if (dc) return read_dc(br, p, count, id == INTER_DC);

    bool repeat = id != PATTERN && get_bits(br, 1);
    unsigned last = 0;
    while (count && !br->error) {
        unsigned n = repeat ? count : 1;
        int v;
        if (id == COLORS) {
            d->last = get_huff(br, &d->high[d->last]);
            v = (d->last << 4) | get_huff(br, &b->tree);
            if (d->revision < 'i') v = 128 + (v & 128 ? -(v & 127) : v);
        } else if (id == PATTERN) {
            v = get_huff(br, &b->tree);
            v |= get_huff(br, &b->tree) << 4;
        } else {
            v = repeat ? get_bits(br, 4) : get_huff(br, &b->tree);
            if (id == X_OFF || id == Y_OFF) v = signed_value(br, v);
            if (!repeat && id <= SUB_TYPES) {
                if (v >= 12) {
                    static const unsigned runs[] = {4, 8, 12, 32};
                    n = runs[v - 12];
                    v = last;
                } else last = v;
            }
        }
        if (n > count) return false;
        memset(p, v, n);
        p += n;
        count -= n;
    }
    return !br->error;
}

static int take(Decoder *d, Reader *br, unsigned id)
{
    Bundle *b = &d->bundles[id];
    if (b->pos >= b->end) {
        br->error = true;
        return 0;
    }
    if (id == INTRA_DC || id == INTER_DC) {
        int16_t dc;
        memcpy(&dc, b->data + b->pos, sizeof(dc));
        b->pos += 2;
        return dc;
    }
    int v = b->data[b->pos++];
    return (id == X_OFF || id == Y_OFF) && v >= 128 ? v - 256 : v;
}

typedef struct { unsigned index, mode; } Node;

/* DCT records scan indices for quantization. Residue records pixel indices
 * for refinement on subsequent bit planes. */
static bool coefficients(Reader *br, int16_t block[64], unsigned indices[64],
                         unsigned *count, bool residue, int masks)
{
    Node list[128];
    unsigned first = 64, end = first;
    for (unsigned i = 4; i <= 44; i += 20) list[end++] = (Node){i, 0};
    if (residue) list[end++] = (Node){0, 2};
    else for (unsigned i = 1; i <= 3; ++i) list[end++] = (Node){i, 3};
    *count = 0;
    int bits = residue ? (int)get_bits(br, 3) : (int)get_bits(br, 4) - 1;
    for (; bits >= 0 && !br->error; --bits) {
        int mask = 1 << bits;
        if (residue) {
            for (unsigned i = 0; i < *count; ++i) {
                if (!get_bits(br, 1)) continue;
                int16_t *v = &block[indices[i]];
                *v += *v < 0 ? -mask : mask;
                if (--masks < 0) return !br->error;
            }
        }
        /* New singletons prepend for the next pass. Appended groups are
         * eligible immediately, as are nodes changing from 0 to 1 to 2. */
        for (unsigned pos = first; pos < end && !br->error;) {
            Node node = list[pos];
            if (!(node.index | node.mode) || !get_bits(br, 1)) {
                ++pos;
                continue;
            }
            if (node.mode == 1) {
                if (end > 125) return false;
                list[pos].mode = 2;
                for (unsigned j = 1; j <= 3; ++j)
                    list[end++] = (Node){node.index + 4 * j, 2};
                continue;
            }
            if (!node.mode) list[pos] = (Node){node.index + 4, 1};
            else list[pos++] = (Node){0, 0};
            unsigned size = node.mode == 3 ? 1 : 4;
            if (node.index > 64 - size) return false;
            for (unsigned j = 0; j < size; ++j) {
                unsigned k = node.index + j;
                if (size == 4 && get_bits(br, 1)) {
                    if (!first) return false;
                    list[--first] = (Node){k, 3};
                    continue;
                }
                if (*count >= 64) return false;
                int mag = mask;
                if (!residue && bits) mag |= get_bits(br, bits);
                block[bink_scan[k]] = signed_value(br, mag);
                indices[(*count)++] = residue ? bink_scan[k] : k;
                if (residue && --masks < 0) return !br->error;
            }
        }
    }
    return !br->error;
}

static bool read_residue(Reader *br, int16_t block[64])
{
    unsigned nz[64], count;
    int masks = get_bits(br, 7);
    return coefficients(br, block, nz, &count, true, masks);
}

static int read_dct_coeffs(Reader *br, int16_t block[64], unsigned idx[64],
                           unsigned *count)
{
    if (!coefficients(br, block, idx, count, false, 0)) return -1;
    int q = get_bits(br, 4);
    return br->error ? -1 : q;
}

static int32_t mul(int factor, int64_t x)
{
    return (int32_t)((factor * x) >> 11);
}

/* Widen the butterfly sums so extreme input coefficients cannot overflow. */
static void butterfly(const int64_t *s, unsigned step, int64_t out[8])
{
    int64_t a0 = s[0] + s[4*step], a1 = s[0] - s[4*step];
    int64_t a2 = s[2*step] + s[6*step], a3 = mul(2896, s[2*step] - s[6*step]);
    int64_t a4 = s[5*step] + s[3*step], a5 = s[5*step] - s[3*step];
    int64_t a6 = s[step] + s[7*step], a7 = s[step] - s[7*step];
    int64_t b0 = a4 + a6, b1 = mul(3784, a5 + a7);
    int64_t b2 = mul(-5352, a5) - b0 + b1;
    int64_t b3 = mul(2896, a6 - a4) - b2;
    int64_t b4 = mul(2217, a7) + b3 - b1;
    out[0] = a0 + a2 + b0;
    out[1] = a1 + a3 - a2 + b2;
    out[2] = a1 - a3 + a2 + b3;
    out[3] = a0 - a2 - b4;
    out[4] = a0 - a2 + b4;
    out[5] = a1 - a3 + a2 - b3;
    out[6] = a1 + a3 - a2 - b2;
    out[7] = a0 + a2 - b0;
}

static bool decode_dct(Decoder *d, Reader *br, uint8_t pixels[64], bool add,
                       int dc, int supplied_q)
{
    int16_t block[64] = {0};
    unsigned idx[64], count;
    block[0] = (int16_t)dc;
    int q;
    if (supplied_q >= 0) {
        if (!coefficients(br, block, idx, &count, false, 0)) return false;
        q = supplied_q;
    } else q = read_dct_coeffs(br, block, idx, &count);
    if (q < 0) return false;
    const uint32_t *quant = add ? d->inter_quant[q] : d->intra_quant[q];
    int64_t input[64] = {0}, temp[64], values[8];
    input[0] = ((int64_t)block[0] * quant[0]) >> 11;
    for (unsigned i = 0; i < count; ++i) {
        unsigned k = idx[i], p = bink_scan[k];
        input[p] = ((int64_t)block[p] * quant[k]) >> 11;
    }
    for (unsigned c = 0; c < 8; ++c) {
        unsigned r = 1;
        while (r < 8 && !input[c + 8*r]) ++r;
        if (r < 8) butterfly(input + c, 8, values);
        for (unsigned y = 0; y < 8; ++y)
            temp[c + 8*y] = r == 8 ? input[c] : values[y];
    }
    for (unsigned y = 0; y < 64; y += 8) {
        butterfly(temp + y, 1, values);
        for (unsigned x = 0; x < 8; ++x) {
            uint8_t v = (uint8_t)((values[x] + 127) >> 8);
            pixels[y+x] = add ? (uint8_t)(pixels[y+x] + v) : v;
        }
    }
    return true;
}

static bool decode_block(Decoder *d, Reader *br, unsigned type, uint8_t pixels[64])
{
    switch (type) {
    case 0:
    case 2:
        break; /* Prediction already copied. */
    case 3: {
        const uint8_t *order = bink_patterns[get_bits(br, 4)];
        unsigned i = 0;
        while (i < 63 && !br->error) {
            unsigned n = take(d, br, RUN) + 1;
            if (n > 64 - i) return false;
            bool same = get_bits(br, 1);
            int color = same ? take(d, br, COLORS) : 0;
            while (n--) pixels[order[i++]] = same ? color : take(d, br, COLORS);
        }
        if (i == 63) pixels[order[i]] = take(d, br, COLORS);
        break;
    }
    case 4: {
        int16_t delta[64] = {0};
        if (!read_residue(br, delta)) return false;
        for (unsigned i = 0; i < 64; ++i) pixels[i] += delta[i];
        break;
    }
    case 5:
    case 7:
        return decode_dct(d, br, pixels, type == 7,
                          take(d, br, type == 7 ? INTER_DC : INTRA_DC), -1);
    case 8: {
        uint8_t colors[2];
        colors[0] = take(d, br, COLORS);
        colors[1] = take(d, br, COLORS);
        for (unsigned i = 0; i < 64; i += 8) {
            int v = take(d, br, PATTERN);
            for (unsigned k = 0; k < 8; ++k) pixels[i+k] = colors[(v >> k) & 1];
        }
        break;
    }
    case 9:
        for (unsigned i = 0; i < 64; ++i) pixels[i] = take(d, br, COLORS);
        break;
    default:
        return false;
    }
    return !br->error;
}

enum { B_TYPES, B_COLORS, B_PATTERN, B_X, B_Y, B_INTRA_DC, B_INTER_DC,
       B_INTRA_Q, B_INTER_Q, B_COEFS, B_COUNT };

static bool refill_b(Decoder *d, Reader *br, unsigned id)
{
    static const uint8_t widths[B_COUNT] = {4,8,8,5,5,11,11,4,4,7};
    static const uint8_t sign[B_COUNT] = {0,0,0,1,1,0,1,0,0,0};
    Bundle *b = &d->bundles[id];
    if (b->done || b->pos < b->end) return true;
    unsigned count = get_bits(br, 13);
    if (!count) { b->done = true; return !br->error; }
    if (count > d->capacity / sizeof(int16_t)) return false;
    b->pos = 0;
    b->end = count * sizeof(int16_t);
    for (unsigned i = 0; i < count; ++i) {
        int v = (int)get_bits(br, widths[id]);
        if (sign[id]) v -= 1 << (widths[id] - 1);
        int16_t value = (int16_t)v;
        memcpy(b->data + i * sizeof(value), &value, sizeof(value));
    }
    return !br->error;
}

static int take_b(Decoder *d, Reader *br, unsigned id)
{
    Bundle *b = &d->bundles[id];
    int16_t value;
    if (b->pos >= b->end) { br->error = true; return 0; }
    memcpy(&value, b->data + b->pos, sizeof(value));
    b->pos += sizeof(value);
    return value;
}

static bool decode_plane_b(Decoder *d, Reader *br, unsigned plane)
{
    bool chroma = plane == 1 || plane == 2;
    unsigned unit = chroma ? 16 : 8;
    unsigned bw = (d->width + unit - 1) / unit;
    unsigned bh = (d->height + unit - 1) / unit;
    unsigned stride = d->pw >> chroma, rows = d->ph >> chroma;
    uint8_t *cur = d->cur[plane];
    memcpy(cur, d->prev[plane], stride * rows);
    for (unsigned i = 0; i < B_COUNT; ++i) {
        d->bundles[i].pos = d->bundles[i].end = 0;
        d->bundles[i].done = false;
    }
    for (unsigned by = 0; by < bh; ++by) {
        for (unsigned i = 0; i < B_COUNT; ++i)
            if (!refill_b(d, br, i)) return false;
        for (unsigned bx = 0; bx < bw; ++bx) {
            unsigned x = bx * 8, y = by * 8;
            uint8_t *dst = cur + y * stride + x;
            unsigned type = (unsigned)take_b(d, br, B_TYPES);
            uint8_t pixels[64];
            if (type == 0) continue;
            if (type == 3 || type == 4 || type == 7) {
                int sx = (int)x + take_b(d, br, B_X);
                int sy = (int)y + take_b(d, br, B_Y) + (d->has_prev ? 0 : -15);
                if (br->error || sx < 0 || sy < 0 ||
                    sx + 8 > (int)stride || sy + 8 > (int)rows) return false;
                for (unsigned r = 0; r < 8; ++r)
                    memcpy(pixels + r * 8, cur + (sy + (int)r) * stride + sx, 8);
            }
            switch (type) {
            case 1: {
                const uint8_t *order = bink_patterns[get_bits(br, 4)];
                unsigned i = 0;
                while (i < 64 && !br->error) {
                    bool same = get_bits(br, 1) != 0;
                    unsigned n = get_bits(br, binkb_runbits[i]) + 1;
                    if (n > 64 - i) return false;
                    int color = same ? take_b(d, br, B_COLORS) : 0;
                    while (n--) pixels[order[i++]] = (uint8_t)(same ? color : take_b(d, br, B_COLORS));
                }
                break;
            }
            case 2:
            case 4: {
                bool add = type == 4;
                int dc = take_b(d, br, add ? B_INTER_DC : B_INTRA_DC);
                int q = take_b(d, br, add ? B_INTER_Q : B_INTRA_Q);
                if (br->error || !decode_dct(d, br, pixels, add, dc, q)) return false;
                break;
            }
            case 3: {
                int16_t delta[64] = {0};
                unsigned idx[64], count;
                int masks = take_b(d, br, B_COEFS);
                if (!coefficients(br, delta, idx, &count, true, masks)) return false;
                for (unsigned i = 0; i < 64; ++i) pixels[i] += delta[i];
                break;
            }
            case 5:
                memset(pixels, take_b(d, br, B_COLORS), sizeof(pixels));
                break;
            case 6: {
                uint8_t colors[2];
                colors[0] = (uint8_t)take_b(d, br, B_COLORS);
                colors[1] = (uint8_t)take_b(d, br, B_COLORS);
                for (unsigned r = 0; r < 8; ++r) {
                    unsigned bits = (unsigned)take_b(d, br, B_PATTERN);
                    for (unsigned c = 0; c < 8; ++c) pixels[r * 8 + c] = colors[(bits >> c) & 1];
                }
                break;
            }
            case 7: break;
            case 8:
                for (unsigned i = 0; i < 64; ++i) pixels[i] = (uint8_t)take_b(d, br, B_COLORS);
                break;
            default: return false;
            }
            if (br->error) return false;
            for (unsigned r = 0; r < 8; ++r) memcpy(dst + r * stride, pixels + r * 8, 8);
        }
    }
    align32(br);
    return !br->error;
}

static bool decode_plane(Decoder *d, Reader *br, unsigned plane)
{
    bool chroma = plane == 1 || plane == 2;
    unsigned unit = chroma ? 16 : 8;
    unsigned bw = (d->width + unit - 1) / unit;
    unsigned bh = (d->height + unit - 1) / unit;
    unsigned stride = d->pw >> chroma, rows = d->ph >> chroma;
    uint8_t *cur = d->cur[plane];
    if (!d->has_prev) memset(cur, chroma ? 128 : 16, stride * rows);
    const uint8_t *ref = d->has_prev ? d->prev[plane] : cur;
    init_bundles(d, br, chroma, bw);
    if (br->error) return false;
    for (unsigned by = 0; by < bh; ++by) {
        for (unsigned i = 0; i < COUNT; ++i)
            if (!refill(d, br, i)) return false;
        for (unsigned bx = 0; bx < bw; ++bx) {
            unsigned x = bx * 8, y = by * 8;
            uint8_t *dst = cur + y * stride + x;
            unsigned type = take(d, br, TYPES);
            bool scaled = type == 1;
            if (scaled) {
                bool covered = (bx | by) & 1;
                ++bx;
                if (covered) continue;
                type = take(d, br, SUB_TYPES);
                if (type != 3 && type != 5 && type != 6 && type != 8 && type != 9)
                    return false;
            }
            if (br->error) return false;
            /* The last chroma tile may have only eight allocated rows or columns. */
            unsigned size = scaled ? 16 : 8;
            unsigned w = stride - x < size ? stride - x : size;
            unsigned h = rows - y < size ? rows - y : size;
            if (type == 6) {
                int color = take(d, br, COLORS);
                if (br->error) return false;
                for (unsigned r = 0; r < h; ++r) memset(dst + r * stride, color, w);
                continue;
            }
            uint8_t pixels[64];
            if (type == 0 || type == 2 || type == 4 || type == 7) {
                int sx = (int)x, sy = (int)y;
                if (type) {
                    sx += take(d, br, X_OFF);
                    sy += take(d, br, Y_OFF);
                }
                if (br->error || sx < 0 || sy < 0 ||
                    sx + 8 > (int)stride || sy + 8 > (int)rows) return false;
                for (unsigned r = 0; r < 8; ++r)
                    memcpy(pixels + r * 8, ref + (sy + r) * stride + sx, 8);
            }
            if (!decode_block(d, br, type, pixels)) return false;
            for (unsigned r = 0; r < h; ++r) {
                if (!scaled) memcpy(dst + r * stride, pixels + 8 * r, 8);
                else for (unsigned c = 0; c < w; ++c)
                    dst[r * stride + c] = pixels[8 * (r / 2) + c / 2];
            }
        }
    }
    align32(br);
    return !br->error;
}

void tod_bink_video_dec_destroy(Decoder *d)
{
    if (!d) return;
    for (unsigned i = 0; i < 4; ++i) {
        free(d->cur[i]);
        free(d->prev[i]);
    }
    for (unsigned i = 0; i < 10; ++i) free(d->bundles[i].data);
    free(d);
}

Decoder *tod_bink_video_dec_create(char revision, uint32_t width,
                                   uint32_t height, uint32_t video_flags)
{
    if (!strchr("bdfghi", revision) || revision == 0 || !width || width > 4096 ||
        !height || height > 4096) return NULL;
    Decoder *d = calloc(1, sizeof(*d));
    if (!d) return NULL;
    d->width = width;
    d->height = height;
    d->pw = (width + 15) & ~15u;
    d->ph = (height + 15) & ~15u;
    d->revision = revision;
    d->swap_planes = revision >= 'h';
    d->has_alpha = (video_flags & 0x00100000u) != 0;
    for (unsigned i = 0; i < (d->has_alpha ? 4u : 3u); ++i) {
        bool chroma = i == 1 || i == 2;
        size_t bytes = d->pw * d->ph / (chroma ? 4 : 1);
        d->cur[i] = malloc(bytes);
        d->prev[i] = malloc(bytes);
        if (!d->cur[i] || !d->prev[i]) goto fail;
        memset(d->cur[i], chroma ? 128 : 16, bytes);
        memset(d->prev[i], chroma ? 128 : 16, bytes);
    }
    d->capacity = ((width + 7) / 8) * ((height + 7) / 8) * (revision == 'b' ? 128u : 64u);
    for (unsigned i = 0; i < (revision == 'b' ? 10u : COUNT); ++i) {
        d->bundles[i].data = malloc(d->capacity);
        if (!d->bundles[i].data) goto fail;
    }
    for (unsigned q = 0; q < 16; ++q) {
        for (unsigned s = 0; s < 16; ++s) {
            unsigned len = bink_tree_lens[q][s];
            for (unsigned j = bink_tree_bits[q][s]; j < 128; j += 1u << len)
                d->lookup[q][j] = (Code){s, len};
        }
        uint64_t num = bink_scale_num[q], den = bink_scale_den[q];
        unsigned inv_scan[64];
        for (unsigned i = 0; i < 64; ++i) inv_scan[bink_scan[i]] = i;
        for (unsigned k = 0; k < 64; ++k) {
            if (revision != 'b') {
                d->intra_quant[q][k] = (bink_base_intra[k] * num + den / 2) / den;
                d->inter_quant[q][k] = (bink_base_inter[k] * num + den / 2) / den;
            } else {
                int64_t div = (int64_t)binkb_den[q] * (1LL << 18);
                d->intra_quant[q][inv_scan[k]] = (uint32_t)((int64_t)binkb_intra_seed[k] * binkb_s[k] * binkb_num[q] / div);
                d->inter_quant[q][inv_scan[k]] = (uint32_t)((int64_t)binkb_inter_seed[k] * binkb_s[k] * binkb_num[q] / div);
            }
        }
    }
    return d;
fail:
    tod_bink_video_dec_destroy(d);
    return NULL;
}

static uint8_t clamp(int v)
{
    return v < 0 ? 0 : v > 255 ? 255 : (uint8_t)v;
}

static void yuv_row(const uint8_t *yp, const uint8_t *up, const uint8_t *vp,
                    const uint8_t *ap, unsigned width, uint8_t *out)
{
    unsigned x = 0;
#if defined(__ARM_NEON) || defined(__aarch64__)
    for (; x + 8 <= width; x += 8) {
        uint8_t ub[8], vb[8];
        for (unsigned i = 0; i < 8; ++i) {
            ub[i] = up[(x + i) / 2];
            vb[i] = vp[(x + i) / 2];
        }
        int16x8_t c = vreinterpretq_s16_u16(vsubl_u8(vld1_u8(yp + x), vdup_n_u8(16)));
        int16x8_t u = vreinterpretq_s16_u16(vsubl_u8(vld1_u8(ub), vdup_n_u8(128)));
        int16x8_t v = vreinterpretq_s16_u16(vsubl_u8(vld1_u8(vb), vdup_n_u8(128)));
        uint8x8x4_t rgba;
        int16x4_t cl = vget_low_s16(c), ch = vget_high_s16(c);
        int16x4_t ul = vget_low_s16(u), uh = vget_high_s16(u);
        int16x4_t vl = vget_low_s16(v), vh = vget_high_s16(v);
        int32x4_t yl = vaddq_s32(vmull_n_s16(cl, 298), vdupq_n_s32(128));
        int32x4_t yh = vaddq_s32(vmull_n_s16(ch, 298), vdupq_n_s32(128));
        uint16x8_t r = vcombine_u16(vqshrun_n_s32(vmlal_n_s16(yl, vl, 409), 8), vqshrun_n_s32(vmlal_n_s16(yh, vh, 409), 8));
        uint16x8_t g = vcombine_u16(vqshrun_n_s32(vmlsl_n_s16(vmlsl_n_s16(yl, ul, 100), vl, 208), 8), vqshrun_n_s32(vmlsl_n_s16(vmlsl_n_s16(yh, uh, 100), vh, 208), 8));
        uint16x8_t b = vcombine_u16(vqshrun_n_s32(vmlal_n_s16(yl, ul, 516), 8), vqshrun_n_s32(vmlal_n_s16(yh, uh, 516), 8));
        rgba.val[0] = vqmovn_u16(r); rgba.val[1] = vqmovn_u16(g);
        rgba.val[2] = vqmovn_u16(b); rgba.val[3] = ap ? vld1_u8(ap + x) : vdup_n_u8(255);
        vst4_u8(out + 4 * x, rgba);
    }
#elif defined(__SSE2__)
    const __m128i zero = _mm_setzero_si128(), bias = _mm_set1_epi32(128);
    const __m128i cy = _mm_set1_epi16(16), cuv = _mm_set1_epi16(128);
    const __m128i kr = _mm_set1_epi32((409 << 16) | 298);
    const __m128i kg = _mm_set1_epi32(((uint32_t)(uint16_t)-208 << 16) | (uint16_t)-100);
    const __m128i kb = _mm_set1_epi32((516 << 16) | 298);
    const __m128i ky = _mm_set1_epi32(298);
    for (; x + 8 <= width; x += 8) {
        uint32_t uc, vc;
        memcpy(&uc, up + x / 2, sizeof uc); memcpy(&vc, vp + x / 2, sizeof vc);
        __m128i c = _mm_sub_epi16(_mm_unpacklo_epi8(_mm_loadl_epi64((const __m128i *)(const void *)(yp + x)), zero), cy);
        __m128i u8 = _mm_cvtsi32_si128((int)uc), v8 = _mm_cvtsi32_si128((int)vc);
        __m128i u = _mm_sub_epi16(_mm_unpacklo_epi8(_mm_unpacklo_epi8(u8, u8), zero), cuv);
        __m128i v = _mm_sub_epi16(_mm_unpacklo_epi8(_mm_unpacklo_epi8(v8, v8), zero), cuv);
        __m128i rl = _mm_add_epi32(_mm_madd_epi16(_mm_unpacklo_epi16(c, v), kr), bias);
        __m128i rh = _mm_add_epi32(_mm_madd_epi16(_mm_unpackhi_epi16(c, v), kr), bias);
        __m128i bl = _mm_add_epi32(_mm_madd_epi16(_mm_unpacklo_epi16(c, u), kb), bias);
        __m128i bh = _mm_add_epi32(_mm_madd_epi16(_mm_unpackhi_epi16(c, u), kb), bias);
        __m128i gl = _mm_add_epi32(_mm_add_epi32(_mm_madd_epi16(_mm_unpacklo_epi16(c, zero), ky), _mm_madd_epi16(_mm_unpacklo_epi16(u, v), kg)), bias);
        __m128i gh = _mm_add_epi32(_mm_add_epi32(_mm_madd_epi16(_mm_unpackhi_epi16(c, zero), ky), _mm_madd_epi16(_mm_unpackhi_epi16(u, v), kg)), bias);
        __m128i r = _mm_packus_epi16(_mm_packs_epi32(_mm_srai_epi32(rl, 8), _mm_srai_epi32(rh, 8)), zero);
        __m128i g = _mm_packus_epi16(_mm_packs_epi32(_mm_srai_epi32(gl, 8), _mm_srai_epi32(gh, 8)), zero);
        __m128i b = _mm_packus_epi16(_mm_packs_epi32(_mm_srai_epi32(bl, 8), _mm_srai_epi32(bh, 8)), zero);
        __m128i a = ap ? _mm_loadl_epi64((const __m128i *)(const void *)(ap + x)) : _mm_set1_epi8((char)255);
        __m128i rg = _mm_unpacklo_epi8(r, g), ba = _mm_unpacklo_epi8(b, a);
        _mm_storeu_si128((__m128i *)(void *)(out + 4 * x), _mm_unpacklo_epi16(rg, ba));
        _mm_storeu_si128((__m128i *)(void *)(out + 4 * x + 16), _mm_unpackhi_epi16(rg, ba));
    }
#endif
    for (; x < width; ++x) {
        int c = yp[x] - 16, u = up[x / 2] - 128, v = vp[x / 2] - 128;
        out[4*x] = clamp((298*c + 409*v + 128) >> 8);
        out[4*x+1] = clamp((298*c - 100*u - 208*v + 128) >> 8);
        out[4*x+2] = clamp((298*c + 516*u + 128) >> 8);
        out[4*x+3] = ap ? ap[x] : 255;
    }
}

bool tod_bink_video_dec_frame(Decoder *d, const uint8_t *video_data, size_t video_len,
                              uint8_t *out_rgba, size_t rgba_cap)
{
    if (!d || !video_data || !video_len || video_len > SIZE_MAX / 8 ||
        !out_rgba || rgba_cap < d->width * d->height * 4) return false;
    Reader br = {video_data, 0, video_len * 8, false};
    if (d->has_alpha) {
        if (d->revision >= 'i') get_bits(&br, 32);
        if (!(d->revision == 'b' ? decode_plane_b(d, &br, 3) : decode_plane(d, &br, 3))) return false;
    }
    if (d->revision >= 'i') get_bits(&br, 32);
    for (unsigned p = 0; p < 3; ++p) {
        unsigned idx = p && d->swap_planes ? p ^ 3 : p;
        if (p && br.bit_pos == br.total_bits) {
            /* Preserve omitted chroma even after a failed frame attempt. */
            memcpy(d->cur[idx], d->prev[idx], d->pw * d->ph / 4);
        } else if (!(d->revision == 'b' ? decode_plane_b(d, &br, idx) : decode_plane(d, &br, idx))) return false;
    }
    for (unsigned i = 0; i < 4; ++i) {
        uint8_t *tmp = d->prev[i];
        d->prev[i] = d->cur[i];
        d->cur[i] = tmp;
    }
    d->has_prev = true;
    const uint8_t *a_plane = d->prev[3];
    for (unsigned y = 0; y < d->height; ++y) {
        unsigned uv = (y / 2) * (d->pw / 2);
        yuv_row(d->prev[0] + y * d->pw, d->prev[1] + uv, d->prev[2] + uv,
                d->has_alpha ? a_plane + y * d->pw : NULL, d->width, out_rgba);
        out_rgba += 4 * d->width;
    }
    return true;
}
