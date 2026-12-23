/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "fmt/world.h"

#include <ctype.h>
#include <stdlib.h>
#include <string.h>

typedef struct reader {
    const uint8_t *data;
    size_t len;
    size_t pos;
    tod_world_status status;
} reader;

typedef struct span {
    const uint8_t *data;
    size_t len;
} span;

static uint16_t le16(const uint8_t *p)
{
    return (uint16_t)(p[0] | (uint16_t)p[1] << 8);
}

static uint32_t le32(const uint8_t *p)
{
    return le16(p) | (uint32_t)le16(p + 2) << 16;
}

static int32_t signed32(uint32_t n)
{
    return n <= INT32_MAX ? (int32_t)n : -1 - (int32_t)(UINT32_MAX - n);
}

static void put32(uint8_t *p, uint32_t n)
{
    for (unsigned i = 0; i < 4; ++i)
        p[i] = (uint8_t)(n >> (8 * i));
}

static bool require(reader *r, bool condition, tod_world_status status)
{
    if (!condition && r->status == TOD_WORLD_OK)
        r->status = status;
    return r->status == TOD_WORLD_OK;
}

static const uint8_t *take(reader *r, size_t n)
{
    if (!require(r, n <= r->len - r->pos, TOD_WORLD_ERR_FORMAT))
        return NULL;
    const uint8_t *p = r->data + r->pos;
    r->pos += n;
    return p;
}

static uint8_t read8(reader *r)
{
    const uint8_t *p = take(r, 1);
    return p ? *p : 0;
}

static uint16_t read16(reader *r)
{
    const uint8_t *p = take(r, 2);
    return p ? le16(p) : 0;
}

static uint32_t read32(reader *r)
{
    const uint8_t *p = take(r, 4);
    return p ? le32(p) : 0;
}

static int32_t read_i32(reader *r)
{
    return signed32(read32(r));
}

static span read_string(reader *r)
{
    size_t n = read8(r);
    return (span){take(r, n), n};
}

static bool printable(span s, bool ascii)
{
    for (size_t i = 0; i < s.len; ++i)
        if (s.data[i] < 0x20 || s.data[i] == 0x7f || (ascii && s.data[i] > 0x7f))
            return false;
    return true;
}

static void copy_string(char *dst, span src)
{
    if (src.len)
        memcpy(dst, src.data, src.len);
    dst[src.len] = '\0';
}

static bool relative_path(span src, char *dst, bool allow_empty, bool single)
{
    if (!src.len) {
        dst[0] = '\0';
        return allow_empty;
    }

    size_t start = 0;
    for (size_t i = 0; i <= src.len; ++i) {
        unsigned c = i == src.len ? '/' : src.data[i];
        if (c == '\\')
            c = '/';
        if (c == '/') {
            size_t n = i - start;
            if (n == 0) {
                if (i == src.len)
                    break;
                return false;
            }
            if ((n == 1 && src.data[start] == '.') ||
                (n == 2 && src.data[start] == '.' && src.data[start + 1] == '.'))
                return false;
            if (single && i < src.len)
                return false;
            start = i + 1;
        } else if (c < 0x20 || c == 0x7f || c == ':') {
            return false;
        }
        dst[i] = (char)c;
    }
    const unsigned last = src.data[src.len - 1];
    dst[src.len - (last == '/' || last == '\\')] = '\0';
    return true;
}

static unsigned fold(unsigned c, bool path)
{
    if (c >= 'A' && c <= 'Z')
        return c + ('a' - 'A');
    return path && c == '\\' ? '/' : c;
}

static bool equal_folded(const char *a, const char *b, bool path)
{
    while (fold((unsigned char)*a, path) == fold((unsigned char)*b, path)) {
        if (!*a)
            return true;
        ++a;
        ++b;
    }
    return false;
}

static bool space(uint8_t c)
{
    return c == ' ' || c == '\t';
}

static bool decimal(span s, unsigned max, uint8_t *out)
{
    if (!s.len)
        return false;
    unsigned value = 0;
    for (size_t i = 0; i < s.len; ++i) {
        if (s.data[i] < '0' || s.data[i] > '9')
            return false;
        value = value * 10 + (s.data[i] - '0');
        if (value > max)
            return false;
    }
    *out = (uint8_t)value;
    return true;
}

void tod_world_ini_free(tod_world_ini *ini)
{
    if (!ini)
        return;
    for (size_t i = 0; i < ini->level_count; ++i) {
        tod_world_level_info *level = &ini->levels[i];
        free(level->level_name);
        free(level->level_dir);
        free(level->lex_prefix);
        free(level->fur_prefix);
        free(level->music_path);
    }
    free(ini->levels);
    *ini = (tod_world_ini){0};
}

static tod_world_status ini_row(const uint8_t *data, size_t len,
                                tod_world_level_info *level)
{
    span cols[8];
    size_t pos = 0;
    for (size_t col = 0; col < 8; ++col) {
        size_t start = pos;
        while (pos < len && data[pos] != ',')
            ++pos;
        if ((pos == len) != (col == 7))
            return TOD_WORLD_ERR_FORMAT;
        size_t end = pos;
        while (start < end && space(data[start]))
            ++start;
        while (end > start && space(data[end - 1]))
            --end;
        cols[col] = (span){data + start, end - start};
        ++pos;
    }

    if (!cols[0].len || !printable(cols[0], true) ||
        !cols[7].len || !printable(cols[7], false) ||
        !decimal(cols[5], 255, &level->ambient_light) ||
        !decimal(cols[6], 31, &level->env_type))
        return TOD_WORLD_ERR_FORMAT;
    if (cols[7].len > TOD_WORLD_MAX_TEXT)
        return TOD_WORLD_ERR_LIMIT;

    char **fields[] = {&level->level_name, &level->level_dir, &level->lex_prefix,
                       &level->fur_prefix, &level->music_path};
    for (size_t i = 0; i < 5; ++i) {
        *fields[i] = malloc(cols[i].len + 1);
        if (!*fields[i])
            return TOD_WORLD_ERR_NOMEM;
        if (i == 0)
            copy_string(*fields[i], cols[i]);
        else if (!relative_path(cols[i], *fields[i], i == 4, i == 2 || i == 3))
            return TOD_WORLD_ERR_FORMAT;
    }
    copy_string(level->display_name, cols[7]);
    return TOD_WORLD_OK;
}

tod_world_status tod_world_ini_open(const void *data, size_t len, tod_world_ini *out)
{
    if (!out || (!data && len))
        return TOD_WORLD_ERR_ARGUMENT;
    if (len > TOD_WORLD_MAX_INI_BYTES)
        return TOD_WORLD_ERR_LIMIT;

    tod_world_ini ini = {0};
    tod_world_status status = TOD_WORLD_OK;
    const uint8_t *bytes = data;
    for (size_t pos = 0; pos < len;) {
        size_t start = pos;
        while (pos < len && bytes[pos] != '\n')
            ++pos;
        size_t end = pos;
        if (pos < len && end > start && bytes[end - 1] == '\r')
            --end;
        while (start < end && space(bytes[start]))
            ++start;
        if (start < end && bytes[start] != '#') {
            if (ini.level_count == TOD_WORLD_MAX_LEVELS) {
                status = TOD_WORLD_ERR_LIMIT;
                break;
            }
            if (!ini.levels) {
                ini.levels = calloc(TOD_WORLD_MAX_LEVELS, sizeof(*ini.levels));
                if (!ini.levels) {
                    status = TOD_WORLD_ERR_NOMEM;
                    break;
                }
            }
            status = ini_row(bytes + start, end - start, &ini.levels[ini.level_count++]);
            if (status != TOD_WORLD_OK)
                break;
        }
        ++pos;
    }
    if (status == TOD_WORLD_OK)
        *out = ini;
    else
        tod_world_ini_free(&ini);
    return status;
}

const tod_world_level_info *tod_world_ini_find(const tod_world_ini *ini,
                                              const char *level_name)
{
    if (ini && level_name)
        for (size_t i = 0; i < ini->level_count; ++i)
            if (equal_folded(ini->levels[i].level_name, level_name, false))
                return &ini->levels[i];
    return NULL;
}

void tod_world_stripped_free(tod_world_stripped *stripped)
{
    if (stripped) {
        free(stripped->points);
        *stripped = (tod_world_stripped){0};
    }
}

tod_world_status tod_world_stripped_open(const void *data, size_t len,
                                        tod_world_stripped *out)
{
    if (!out || (!data && len))
        return TOD_WORLD_ERR_ARGUMENT;
    if (len > TOD_WORLD_MAX_STRIPPED_BYTES)
        return TOD_WORLD_ERR_LIMIT;
    if (len < 56)
        return TOD_WORLD_ERR_FORMAT;

    reader r = {data, len, 0, TOD_WORLD_OK};
    tod_world_stripped s = {0};
    s.version = read32(&r);
    s.point_count = read32(&r);
    if (!require(&r, s.version == 0, TOD_WORLD_ERR_FORMAT) ||
        !require(&r, s.point_count <= TOD_WORLD_MAX_POINTS, TOD_WORLD_ERR_LIMIT) ||
        !require(&r, s.point_count <= (len - 56) / 10, TOD_WORLD_ERR_FORMAT))
        return r.status;
    if (s.point_count) {
        s.points = calloc(s.point_count, sizeof(*s.points));
        if (!s.points)
            return TOD_WORLD_ERR_NOMEM;
    }
    for (uint32_t i = 0; i < s.point_count; ++i) {
        span name = read_string(&r);
        if (!require(&r, name.len != 0, TOD_WORLD_ERR_FORMAT) ||
            !require(&r, name.len <= TOD_WORLD_MAX_TEXT, TOD_WORLD_ERR_LIMIT) ||
            !require(&r, printable(name, true), TOD_WORLD_ERR_FORMAT))
            break;
        copy_string(s.points[i].name, name);
        s.points[i].world_x = read_i32(&r);
        s.points[i].world_y = read_i32(&r);
    }
    if (require(&r, len - r.pos == 48, TOD_WORLD_ERR_FORMAT)) {
        for (size_t i = 0; i < 4; ++i)
            s.px_bbox[i] = read_i32(&r);
        for (size_t i = 0; i < 4; ++i)
            s.uv_bbox[i] = read_i32(&r);
        for (size_t i = 0; i < 4; ++i)
            s.stats[i] = read32(&r);
        require(&r, s.uv_bbox[0] <= s.uv_bbox[1] && s.uv_bbox[2] <= s.uv_bbox[3],
                TOD_WORLD_ERR_FORMAT);
    }
    if (r.status == TOD_WORLD_OK)
        *out = s;
    else
        tod_world_stripped_free(&s);
    return r.status;
}

const tod_world_point *tod_world_stripped_find(const tod_world_stripped *stripped,
                                              const char *name)
{
    if (stripped && name)
        for (uint32_t i = 0; i < stripped->point_count; ++i)
            if (equal_folded(stripped->points[i].name, name, false))
                return &stripped->points[i];
    return NULL;
}

typedef struct walk_bits {
    const uint8_t *data;
    size_t len;
    size_t pos;
    size_t chunk_end;
    unsigned bits;
    unsigned available;
} walk_bits;

static bool walk_read_bits(walk_bits *b, unsigned width, unsigned *out)
{
    while (b->available < width) {
        if (b->pos == b->len)
            return false;
        if (b->pos == b->chunk_end) {
            size_t chunk = (size_t)b->data[b->pos++] + 1;
            if (chunk > b->len - b->pos)
                return false;
            b->chunk_end = b->pos + chunk;
        }
        b->bits |= (unsigned)b->data[b->pos++] << b->available;
        b->available += 8;
    }
    *out = b->bits & ((1u << width) - 1);
    b->bits >>= width;
    b->available -= width;
    return true;
}

static bool walk_decode(walk_bits *bits, uint8_t *grid, size_t expected)
{
    uint16_t prefix[4096];
    uint8_t suffix[4096], reverse[4096];
    unsigned code;
    if (!walk_read_bits(bits, 3, &code) || code != 7)
        return false;
    unsigned width = 9, next = 256, old = 0;
    uint8_t first = 0;
    bool have_old = false;

    for (size_t pos = 0; pos < expected;) {
        if (!walk_read_bits(bits, width, &code) || code > next ||
            (!have_old && code >= 256))
            return false;
        unsigned phrase = code;
        size_t count = 0;
        if (code == next) {
            reverse[count++] = first;
            phrase = old;
        }
        while (phrase >= 256) {
            reverse[count++] = suffix[phrase];
            phrase = prefix[phrase];
        }
        first = (uint8_t)phrase;
        reverse[count++] = first;
        if (count > expected - pos)
            return false;
        while (count)
            grid[pos++] = reverse[--count];

        if (have_old) {
            prefix[next] = (uint16_t)old;
            suffix[next++] = first;
            if (next == (1u << width) && width < 12)
                ++width;
        }
        old = code;
        have_old = true;
        if (next == 4096) {
            width = 9;
            next = 256;
            have_old = false;
        }
    }
    return true;
}

void tod_world_walk_free(tod_world_walk *walk)
{
    if (walk) {
        free(walk->grid);
        *walk = (tod_world_walk){0};
    }
}

tod_world_status tod_world_walk_open(const void *data, size_t len, tod_world_walk *out)
{
    if (!out || (!data && len))
        return TOD_WORLD_ERR_ARGUMENT;
    if (len > TOD_WORLD_MAX_WALK_BYTES)
        return TOD_WORLD_ERR_LIMIT;
    if (len <= 12)
        return TOD_WORLD_ERR_FORMAT;

    const uint8_t *bytes = data;
    tod_world_walk walk = {.version = le32(bytes), .width = le32(bytes + 4),
                           .height = le32(bytes + 8)};
    if (walk.version || !walk.width || !walk.height)
        return TOD_WORLD_ERR_FORMAT;
    uint64_t cells = (uint64_t)walk.width * walk.height;
    if (walk.width > TOD_WORLD_MAX_WALK_DIM || walk.height > TOD_WORLD_MAX_WALK_DIM ||
        cells > TOD_WORLD_MAX_WALK_CELLS)
        return TOD_WORLD_ERR_LIMIT;
    for (size_t pos = 12; pos < len;) {
        size_t n = (size_t)bytes[pos++] + 1;
        if (n > len - pos)
            return TOD_WORLD_ERR_FORMAT;
        pos += n;
    }
    walk.row_stride = (walk.width + 7u) / 8u;
    walk.grid_bytes = ((size_t)cells + 7u) / 8u;
    walk.grid = malloc(walk.grid_bytes);
    if (!walk.grid)
        return TOD_WORLD_ERR_NOMEM;
    walk_bits bits = {.data = bytes, .len = len, .pos = 12, .chunk_end = 12};
    if (!walk_decode(&bits, walk.grid, walk.grid_bytes)) {
        tod_world_walk_free(&walk);
        return TOD_WORLD_ERR_FORMAT;
    }
    *out = walk;
    return TOD_WORLD_OK;
}

bool tod_world_walk_blocked(const tod_world_walk *walk, int32_t gx, int32_t gy)
{
    if (!walk || !walk->grid || gx < 0 || gy < 0 ||
        (uint32_t)gx >= walk->width || (uint32_t)gy >= walk->height)
        return true;
    size_t bit = (size_t)gy * walk->width + (uint32_t)gx;
    return (walk->grid[bit >> 3] & (1u << (bit & 7u))) != 0;
}

static int32_t floor_div32(int64_t x)
{
    return (int32_t)(x >= 0 ? x / 32 : -((-x + 31) / 32));
}

static int64_t floor100(int64_t x)
{
    return x - x % 100 - (x % 100 < 0 ? 100 : 0);
}

static int64_t ceil100(int64_t x)
{
    return x - x % 100 + (x % 100 > 0 ? 100 : 0);
}

static int32_t clamp_cell(int64_t x)
{
    if (x < INT32_MIN)
        return INT32_MIN;
    if (x > INT32_MAX)
        return INT32_MAX;
    return (int32_t)x;
}

void tod_world_walk_world_to_cell(const tod_world_walk *walk,
                                const tod_world_stripped *stripped,
                                int32_t px, int32_t py, int32_t *out_gx, int32_t *out_gy)
{
    if (!walk || !stripped)
        return;
    int64_t origin_u = floor100(stripped->uv_bbox[0]);
    int64_t origin_v = ceil100(stripped->uv_bbox[3]) - walk->height;
    if (out_gx)
        *out_gx = clamp_cell(floor_div32(px - 2 * (int64_t)py) - origin_u);
    if (out_gy)
        *out_gy = clamp_cell(floor_div32(px + 2 * (int64_t)py) - origin_v);
}

bool tod_world_walk_world_blocked(const tod_world_walk *walk,
                                  const tod_world_stripped *stripped, int32_t px, int32_t py)
{
    int32_t gx = -1, gy = -1;
    tod_world_walk_world_to_cell(walk, stripped, px, py, &gx, &gy);
    return tod_world_walk_blocked(walk, gx, gy);
}

static const char res_tags[][5] = {"RGRA", "RANI", "RPLT", "RSND"};

static tod_world_res_kind read_kind(reader *r)
{
    const uint8_t *tag = take(r, 4);
    if (tag)
        for (size_t i = 0; i < sizeof(res_tags) / sizeof(*res_tags); ++i)
            if (memcmp(tag, res_tags[i], 4) == 0)
                return (tod_world_res_kind)i;
    require(r, false, TOD_WORLD_ERR_FORMAT);
    return TOD_WORLD_RES_RGRA;
}

static bool s8_header(const uint8_t *p, size_t n)
{
    return n >= 44 && memcmp(p, "SPR8v3.1", 8) == 0;
}

void tod_world_rex_free(tod_world_rex *rex)
{
    if (rex) {
        free(rex->entries);
        free(rex->owned_data);
        *rex = (tod_world_rex){0};
    }
}

tod_world_status tod_world_rex_open(const void *data, size_t len,
                                   bool is_quad_rex, tod_world_rex *out)
{
    if (!out || (!data && len))
        return TOD_WORLD_ERR_ARGUMENT;
    if (len > TOD_WORLD_MAX_REX_BYTES)
        return TOD_WORLD_ERR_LIMIT;
    if (len < 8 || memcmp(data, "IRES", 4) != 0)
        return TOD_WORLD_ERR_FORMAT;
    reader r = {data, len, 4, TOD_WORLD_OK};
    tod_world_rex rex = {.is_quad_rex = is_quad_rex, .entry_count = read32(&r)};
    if (rex.entry_count > TOD_WORLD_MAX_REX_ENTRIES)
        return TOD_WORLD_ERR_LIMIT;
    if (rex.entry_count > (len - 8) / 10)
        return TOD_WORLD_ERR_FORMAT;
    if (rex.entry_count) {
        rex.entries = calloc(rex.entry_count, sizeof(*rex.entries));
        if (!rex.entries)
            return TOD_WORLD_ERR_NOMEM;
    }

    for (uint32_t i = 0; i < rex.entry_count && r.status == TOD_WORLD_OK; ++i) {
        tod_world_rex_entry *e = &rex.entries[i];
        e->kind = read_kind(&r);
        span name = read_string(&r);
        if (!require(&r, name.len != 0, TOD_WORLD_ERR_FORMAT) ||
            !require(&r, name.len <= TOD_WORLD_MAX_REX_NAME, TOD_WORLD_ERR_LIMIT) ||
            !require(&r, relative_path(name, e->name, false, false), TOD_WORLD_ERR_FORMAT))
            break;
        if (is_quad_rex && e->kind == TOD_WORLD_RES_RGRA)
            for (size_t j = 0; j < 4; ++j)
                e->meta[j] = read32(&r);
        e->payload_hdr_offset = read32(&r);
    }
    for (uint32_t i = 0; i < rex.entry_count && r.status == TOD_WORLD_OK; ++i) {
        tod_world_rex_entry *e = &rex.entries[i];
        size_t off = e->payload_hdr_offset;
        if (!require(&r, off >= r.pos && off <= len - 8, TOD_WORLD_ERR_FORMAT))
            break;
        const uint8_t *header = r.data + off;
        e->payload_size = le32(header + 4);
        if (!require(&r, memcmp(header, res_tags[e->kind], 4) == 0 &&
                     e->payload_size <= len - off - 8, TOD_WORLD_ERR_FORMAT))
            break;
        const uint8_t *p = header + 8;
        size_t n = e->payload_size;
        bool valid;
        if (e->kind == TOD_WORLD_RES_RPLT)
            valid = n == TOD_S8_PALETTE_BYTES || s8_header(p, n);
        else if (e->kind == TOD_WORLD_RES_RSND)
            valid = n >= 12 && memcmp(p, "RIFF", 4) == 0;
        else
            valid = s8_header(p, n) && le32(p + 8) == n;
        require(&r, valid, TOD_WORLD_ERR_FORMAT);
        e->payload = p;
    }
    if (r.status == TOD_WORLD_OK)
        *out = rex;
    else
        tod_world_rex_free(&rex);
    return r.status;
}

const tod_world_rex_entry *tod_world_rex_find(const tod_world_rex *rex,
                                            const char *name)
{
    if (rex && name)
        for (uint32_t i = 0; i < rex->entry_count; ++i)
            if (equal_folded(rex->entries[i].name, name, true))
                return &rex->entries[i];
    return NULL;
}

tod_world_status tod_world_rex_open_s8(const tod_world_rex_entry *entry, tod_s8 **out_s8)
{
    if (!entry || !out_s8 || !entry->payload)
        return TOD_WORLD_ERR_ARGUMENT;
    size_t n = entry->payload_size;
    if (n > TOD_S8_MAX_FILE_BYTES + 1u)
        return TOD_WORLD_ERR_LIMIT;
    if ((entry->kind != TOD_WORLD_RES_RGRA && entry->kind != TOD_WORLD_RES_RANI &&
         entry->kind != TOD_WORLD_RES_RPLT) ||
        (entry->kind == TOD_WORLD_RES_RPLT && n == TOD_S8_PALETTE_BYTES) ||
        !s8_header(entry->payload, n))
        return TOD_WORLD_ERR_FORMAT;

    size_t normalized = n;
    if (n & 1u)
        normalized = entry->payload[n - 1] == 0 ? n - 1 : n + 1;
    if (normalized > TOD_S8_MAX_FILE_BYTES)
        return TOD_WORLD_ERR_LIMIT;
    uint8_t *buf = malloc(normalized);
    if (!buf)
        return TOD_WORLD_ERR_NOMEM;
    memcpy(buf, entry->payload, normalized < n ? normalized : n);
    if (normalized != n) {
        if (normalized > n)
            buf[n] = 0;
        put32(buf + 8, (uint32_t)normalized);
    }
    size_t f0 = le32(buf + 40);
    if (f0 <= normalized - TOD_S8_FRAME_HEADER_BYTES && buf[f0 + 16] == 0)
        buf[24] |= TOD_S8_FLAG_ALPHA_OP;

    tod_s8 *s8 = NULL;
    tod_s8_status status = tod_s8_open(buf, normalized, &s8);
    free(buf);
    if (status == TOD_S8_OK)
        status = tod_s8_validate_all(s8);
    if (status == TOD_S8_OK && entry->kind == TOD_WORLD_RES_RPLT &&
        tod_s8_palette_count(s8) == 0)
        status = TOD_S8_ERR_NO_PALETTE;
    if (status == TOD_S8_OK) {
        *out_s8 = s8;
        return TOD_WORLD_OK;
    }
    tod_s8_free(s8);
    if (status == TOD_S8_ERR_LIMIT)
        return TOD_WORLD_ERR_LIMIT;
    if (status == TOD_S8_ERR_NOMEM)
        return TOD_WORLD_ERR_NOMEM;
    return TOD_WORLD_ERR_FORMAT;
}

tod_world_status tod_world_rex_get_palette(const tod_world_rex_entry *entry,
                                          tod_s8_palette *out_pal)
{
    if (!entry || !out_pal || !entry->payload)
        return TOD_WORLD_ERR_ARGUMENT;
    if (entry->kind != TOD_WORLD_RES_RPLT)
        return TOD_WORLD_ERR_FORMAT;
    tod_s8_palette pal;
    if (entry->payload_size == TOD_S8_PALETTE_BYTES) {
        for (size_t i = 0; i < TOD_S8_PALETTE_ENTRIES; ++i)
            pal.rgb565[i] = le16(entry->payload + 2 * i);
    } else {
        tod_s8 *s8;
        tod_world_status status = tod_world_rex_open_s8(entry, &s8);
        if (status != TOD_WORLD_OK)
            return status;
        bool found = tod_s8_palette_get(s8, 0, &pal);
        tod_s8_free(s8);
        if (!found)
            return TOD_WORLD_ERR_FORMAT;
    }
    *out_pal = pal;
    return TOD_WORLD_OK;
}

typedef struct lex_property {
    span key;
    span value;
} lex_property;

typedef struct lex_props {
    const struct lex_props *parent;
    span script;
    span name;
    uint32_t count;
    lex_property kv[TOD_WORLD_MAX_LEX_KV];
} lex_props;

typedef struct lex_reader {
    reader wire;
    tod_world_lex scene;
    size_t sprite_cap, spawn_cap, portal_cap, ocol_cap, light_cap;
    size_t sort_group_cap, sort_vert_cap;
} lex_reader;

typedef struct lex_position {
    bool found;
    int32_t x, y;
} lex_position;

typedef enum entity_kind {
    EGRA, EANI, ELIT, ESND, ECHR, EGRP, EMLT, ESRT, ECOL
} entity_kind;

static const char entity_tags[][5] = {
    "EGRA", "EANI", "ELIT", "ESND", "ECHR", "EGRP", "EMLT", "ESRT", "ECOL"
};

static bool read_tag(reader *r, const char tag[4])
{
    const uint8_t *p = take(r, 4);
    return require(r, p && memcmp(p, tag, 4) == 0, TOD_WORLD_ERR_FORMAT);
}

static bool plausible_count(reader *r, uint32_t count, size_t min_size)
{
    return require(r, count <= (r->len - r->pos) / min_size, TOD_WORLD_ERR_FORMAT);
}

static void *lex_grow(reader *r, void *entries, size_t count, size_t *cap,
                      size_t limit, size_t item_size)
{
    if (!require(r, count < limit, TOD_WORLD_ERR_LIMIT))
        return NULL;
    if (count < *cap)
        return entries;
    size_t size = *cap ? *cap * 2 : 8;
    void *grown = realloc(entries, size * item_size);
    if (!require(r, grown != NULL, TOD_WORLD_ERR_NOMEM))
        return NULL;
    *cap = size;
    return grown;
}

static void read_props(reader *r, lex_props *props)
{
    props->script = read_string(r);
    props->count = read32(r);
    if (!require(r, props->count <= TOD_WORLD_MAX_LEX_KV, TOD_WORLD_ERR_LIMIT))
        return;
    for (uint32_t i = 0; i < props->count && r->status == TOD_WORLD_OK; ++i) {
        props->kv[i].key = read_string(r);
        props->kv[i].value = read_string(r);
    }
    props->name = read_string(r);
}

static bool span_eq(span a, span b)
{
    return a.len == b.len && (!a.len || memcmp(a.data, b.data, a.len) == 0);
}

static bool span_is(span s, const char *str)
{
    return span_eq(s, (span){(const uint8_t *)str, strlen(str)});
}

static span unquote(span s)
{
    if (s.len >= 2 && s.data[0] == '"' && s.data[s.len - 1] == '"')
        return (span){s.data + 1, s.len - 2};
    return s;
}

static span property(const lex_props *props, span key, bool inherit)
{
    for (; props; props = inherit ? props->parent : NULL) {
        bool reference = false;
        for (uint32_t i = 0; i < props->count; ++i) {
            if (!span_eq(key, props->kv[i].key))
                continue;
            span value = unquote(props->kv[i].value);
            if (value.len < 2 || value.data[0] != ':' || value.data[1] != ':')
                return value;
            key = (span){value.data + 2, value.len - 2};
            reference = true;
            break;
        }
        if (reference)
            inherit = true;
    }
    return (span){0};
}

static span local_property(const lex_props *props, const char *key)
{
    return property(props, (span){(const uint8_t *)key, strlen(key)}, false);
}

static void portal_text(char dst[64], span src)
{
    if (src.len > TOD_WORLD_MAX_TEXT)
        src.len = TOD_WORLD_MAX_TEXT;
    copy_string(dst, src);
}

static bool portal_script(span script)
{
    return span_is(script, "TriggerStairs") || span_is(script, "TriggerLevelChange") ||
           span_is(script, "PortalGate");
}

static bool span_ci_is(span s, const char *str)
{
    size_t len = strlen(str);
    if (s.len != len)
        return false;
    for (size_t i = 0; i < len; ++i) {
        int ca = tolower((unsigned char)s.data[i]);
        int cb = tolower((unsigned char)str[i]);
        if (ca != cb)
            return false;
    }
    return true;
}

static bool ci_has(const char *hay, const char *needle)
{
    if (!hay || !needle)
        return false;
    size_t hlen = strlen(hay);
    size_t nlen = strlen(needle);
    if (nlen > hlen)
        return false;
    for (size_t i = 0; i <= hlen - nlen; ++i) {
        bool match = true;
        for (size_t j = 0; j < nlen; ++j) {
            if (tolower((unsigned char)hay[i + j]) != tolower((unsigned char)needle[j])) {
                match = false;
                break;
            }
        }
        if (match)
            return true;
    }
    return false;
}

static bool anim_should_loop(const lex_props *props, const char *res_name)
{
    span eff = (span){0};
    for (const lex_props *p = props; p; p = p->parent) {
        if (p->script.len > 0) {
            eff = p->script;
            break;
        }
    }
    if (span_ci_is(eff, "AnimRunLooped"))
        return true;
    if (!span_ci_is(eff, "MultistateAutoStep") &&
        !span_ci_is(eff, "AnimRunOnce") &&
        !span_ci_is(eff, "(None)") &&
        !span_ci_is(eff, "AnimPause") &&
        !span_ci_is(eff, "AnimStop") &&
        (ci_has(res_name, "LANTERN") ||
         ci_has(res_name, "LAMP") ||
         ci_has(res_name, "FLAG") ||
         ci_has(res_name, "HIBACHI") ||
         ci_has(res_name, "STEAM") ||
         ci_has(res_name, "FOG") ||
         ci_has(res_name, "WATER") ||
         ci_has(res_name, "PORTAL") ||
         ci_has(res_name, "TORCH") ||
         ci_has(res_name, "FIRE") ||
         ci_has(res_name, "FLIES") ||
         ci_has(res_name, "CANDLE")))
        return true;
    return false;
}

static void add_sprite(lex_reader *lex, entity_kind kind, lex_position pos, bool alt,
                       uint8_t emlt_state, const lex_props *props, int32_t emlt_id)
{
    reader *r = &lex->wire;
    tod_world_lex_sprite s = {.x = pos.x, .y = pos.y, .sort_y = pos.y,
                              .sort_group = -1, .emlt_id = emlt_id,
                              .emlt_state = emlt_state,
                              .alt_state = alt, .is_anim = kind == EANI};
    s.flags = read16(r);
    s.res_idx = read32(r);
    if (s.is_anim) {
        s.speed_bits = read32(r);
        s.pal_or_mode = read32(r);
        s.extra = read32(r);
    } else {
        s.pal_idx = read32(r);
    }
    if (!require(r, s.res_idx < lex->scene.res_count, TOD_WORLD_ERR_FORMAT))
        return;
    if (s.is_anim)
        s.loop_anim = anim_should_loop(props, lex->scene.resources[s.res_idx].name);
    tod_world_lex_sprite *sprites =
        lex_grow(r, lex->scene.sprites, lex->scene.sprite_count, &lex->sprite_cap,
                 TOD_WORLD_MAX_LEX_SPRITES, sizeof(s));
    if (sprites) {
        lex->scene.sprites = sprites;
        sprites[lex->scene.sprite_count++] = s;
    }
}

static void add_light(lex_reader *lex, lex_position pos, bool alt)
{
    reader *r = &lex->wire;
    uint32_t radius = read32(r);
    uint32_t rgba = read32(r);
    tod_world_lex_light s = {.x = pos.x, .y = pos.y, .radius = radius, .rgba = rgba, .alt_state = alt};
    tod_world_lex_light *lights =
        lex_grow(r, lex->scene.lights, lex->scene.light_count, &lex->light_cap,
                 TOD_WORLD_MAX_LEX_LIGHTS, sizeof(s));
    if (lights) {
        lex->scene.lights = lights;
        lights[lex->scene.light_count++] = s;
    }
}

static void add_spawn(lex_reader *lex, lex_position pos, bool alt)
{
    reader *r = &lex->wire;
    tod_world_lex_spawn s = {.x = pos.x, .y = pos.y, .alt_state = alt};
    s.flags = read8(r);
    span id = read_string(r);
    if (!require(r, id.len > 0, TOD_WORLD_ERR_FORMAT) ||
        !require(r, id.len <= TOD_WORLD_MAX_TEXT, TOD_WORLD_ERR_LIMIT) ||
        !require(r, printable(id, true), TOD_WORLD_ERR_FORMAT))
        return;
    copy_string(s.char_or_group_id, id);
    tod_world_lex_spawn *spawns =
        lex_grow(r, lex->scene.spawns, lex->scene.spawn_count, &lex->spawn_cap,
                 TOD_WORLD_MAX_LEX_SPAWNS, sizeof(s));
    if (spawns) {
        lex->scene.spawns = spawns;
        spawns[lex->scene.spawn_count++] = s;
    }
}

static lex_position read_position(reader *r)
{
    int32_t x = read_i32(r);
    int32_t y = read_i32(r);
    return (lex_position){r->status == TOD_WORLD_OK, x, y};
}

static lex_position read_ocols(lex_reader *lex, bool alt, uint8_t emlt_state, lex_position *first, int32_t emlt_id)
{
    reader *r = &lex->wire;
    uint32_t count = read32(r);
    int64_t sum_x = 0, sum_y = 0;
    uint32_t total = 0;
    if (!require(r, count <= TOD_WORLD_MAX_LEX_OCOLS_PER_OBJECT, TOD_WORLD_ERR_LIMIT))
        return (lex_position){0};
    for (uint32_t i = 0; i < count && r->status == TOD_WORLD_OK; ++i) {
        if (!read_tag(r, "OCOL"))
            break;
        uint32_t n = read32(r);
        if (!require(r, n != 0, TOD_WORLD_ERR_FORMAT) ||
            !require(r, n <= TOD_WORLD_MAX_LEX_VERTS, TOD_WORLD_ERR_LIMIT) ||
            !plausible_count(r, n, 8))
            break;
        tod_world_lex_ocol *oc =
            lex_grow(r, lex->scene.ocols, lex->scene.ocol_count, &lex->ocol_cap,
                     TOD_WORLD_MAX_LEX_OCOLS, sizeof(*oc));
        if (!oc)
            break;
        lex->scene.ocols = oc;
        oc += lex->scene.ocol_count++;
        *oc = (tod_world_lex_ocol){.vertex_count = n, .alt_state = alt,
                                   .emlt_id = emlt_id, .emlt_state = emlt_state,
                                   .min_x = INT32_MAX, .min_y = INT32_MAX,
                                   .max_x = INT32_MIN, .max_y = INT32_MIN};
        oc->vertices = malloc(n * sizeof(*oc->vertices));
        if (!require(r, oc->vertices != NULL, TOD_WORLD_ERR_NOMEM))
            break;
        for (uint32_t j = 0; j < n; ++j) {
            lex_position p = read_position(r);
            if (!first->found)
                *first = p;
            oc->vertices[j] = (tod_world_lex_vertex){p.x, p.y};
            if (p.x < oc->min_x) oc->min_x = p.x;
            if (p.x > oc->max_x) oc->max_x = p.x;
            if (p.y < oc->min_y) oc->min_y = p.y;
            if (p.y > oc->max_y) oc->max_y = p.y;
            sum_x += p.x;
            sum_y += p.y;
        }
        total += n;
        oc->flags = read32(r);
    }
    if (!total)
        return (lex_position){0};
    return (lex_position){true, (int32_t)(sum_x / total), (int32_t)(sum_y / total)};
}

static lex_position read_entity(lex_reader *lex, const lex_props *parent,
                                unsigned depth, bool alt,
                                uint8_t emlt_state, int32_t emlt_id)
{
    reader *r = &lex->wire;
    lex_position own = {0}, first = {0}, centroid = {0};
    if (!require(r, depth <= TOD_WORLD_MAX_LEX_DEPTH, TOD_WORLD_ERR_LIMIT))
        return first;
    const uint8_t *tag = take(r, 4);
    if (!tag)
        return first;
    size_t i = 0;
    while (i < sizeof(entity_tags) / sizeof(*entity_tags) &&
           memcmp(tag, entity_tags[i], 4) != 0)
        ++i;
    if (!require(r, i < sizeof(entity_tags) / sizeof(*entity_tags), TOD_WORLD_ERR_FORMAT))
        return first;
    entity_kind kind = (entity_kind)i;
    if (kind <= ECHR)
        own = read_position(r);
    lex_props props = {.parent = parent};
    read_props(r, &props);
    if (r->status != TOD_WORLD_OK)
        return first;

    size_t portal_index = lex->scene.portal_count;
    bool portal = portal_script(props.script);
    if (portal) {
        tod_world_lex_portal *portals =
            lex_grow(r, lex->scene.portals, portal_index, &lex->portal_cap,
                     TOD_WORLD_MAX_LEX_PORTALS, sizeof(*portals));
        if (!portals)
            return first;
        lex->scene.portals = portals;
        ++lex->scene.portal_count;
    }
    switch (kind) {
    case EGRA:
    case EANI:
        add_sprite(lex, kind, own, alt, emlt_state, &props, emlt_id);
        break;
    case ELIT:
        add_light(lex, own, alt);
        break;
    case ESND:
        take(r, 22);
        break;
    case ECHR:
        add_spawn(lex, own, alt);
        break;
    case EGRP:
    case EMLT:
    case ESRT:
    case ECOL: {
        if (kind == EGRP || kind == EMLT) {
            read16(r);
        } else {
            take(r, 2);
            uint8_t flag = read8(r);
            if (require(r, flag <= 1, TOD_WORLD_ERR_FORMAT) && flag)
                own = read_position(r);
        }
        uint32_t n = read32(r);
        if ((kind == EGRP || kind == EMLT) &&
            !require(r, n <= TOD_WORLD_MAX_LEX_CHILDREN, TOD_WORLD_ERR_LIMIT))
            break;
        if (!plausible_count(r, n, 4))
            break;
        size_t first_sprite = lex->scene.sprite_count;
        int32_t child_emlt = (kind == EMLT) ? (emlt_id >= 0 ? emlt_id : (int32_t)lex->scene.emlt_count++) : emlt_id;
        for (uint32_t j = 0; j < n && r->status == TOD_WORLD_OK; ++j) {
            uint8_t child_state = emlt_state;
            if (kind == EMLT) {
                if (emlt_id < 0)
                    child_state = (j == 0u) ? 0u : ((j + 1u == n) ? 1u : 2u);
                else if (j > 0u)
                    child_state = 2u;
            }
            lex_position p = read_entity(lex, &props, depth + 1,
                                         alt || (kind == EMLT && j > 0u),
                                         child_state, child_emlt);
            if (!first.found)
                first = p;
        }
        if (kind == ESRT || kind == ECOL)
            centroid = read_ocols(lex, alt, emlt_state, &first, emlt_id);
        if (kind == ESRT) {
            uint32_t verts = read32(r);
            if (!require(r, verts <= TOD_WORLD_MAX_LEX_VERTS, TOD_WORLD_ERR_LIMIT) ||
                !plausible_count(r, verts, 8))
                break;
            uint32_t voff = (uint32_t)lex->scene.sort_vert_count;
            for (uint32_t j = 0; j < verts && r->status == TOD_WORLD_OK; ++j) {
                lex_position p = read_position(r);
                if (!first.found)
                    first = p;
                tod_world_lex_vertex *sv =
                    lex_grow(r, lex->scene.sort_verts, lex->scene.sort_vert_count,
                             &lex->sort_vert_cap, TOD_WORLD_MAX_LEX_SORT_VERTS, sizeof(*sv));
                if (sv) {
                    lex->scene.sort_verts = sv;
                    sv[lex->scene.sort_vert_count++] = (tod_world_lex_vertex){p.x, p.y};
                }
            }
            uint8_t sort_mode = read8(r);
            if (r->status != TOD_WORLD_OK)
                break;
            if (verts > 0) {
                tod_world_lex_sort_group *sg =
                    lex_grow(r, lex->scene.sort_groups, lex->scene.sort_group_count,
                             &lex->sort_group_cap, TOD_WORLD_MAX_LEX_SORT_GROUPS, sizeof(*sg));
                if (!sg)
                    break;
                lex->scene.sort_groups = sg;
                size_t grp_idx = lex->scene.sort_group_count++;
                sg[grp_idx] = (tod_world_lex_sort_group){
                    .vert_offset = voff,
                    .vert_count = (uint16_t)verts,
                    .sort_mode = sort_mode
                };
                for (size_t j = first_sprite; j < lex->scene.sprite_count; ++j) {
                    tod_world_lex_sprite *s = &lex->scene.sprites[j];
                    if (s->sort_group < 0) {
                        s->in_sortable = true;
                        s->sort_group = (int32_t)grp_idx;
                        uint32_t rw = (lex->scene.resources && s->res_idx < lex->scene.res_count)
                                      ? lex->scene.resources[s->res_idx].w : 0u;
                        int32_t mid_x = s->x + (int32_t)(rw / 2u);
                        s->sort_y = tod_world_lex_eval_sort_y(&lex->scene, (int32_t)grp_idx, mid_x, s->y);
                    }
                }
            } else {
                for (size_t j = first_sprite; j < lex->scene.sprite_count; ++j) {
                    tod_world_lex_sprite *s = &lex->scene.sprites[j];
                    if (!s->in_sortable) {
                        s->in_sortable = true;
                        s->sort_y = own.found ? own.y : s->y;
                    }
                }
            }
        }
        break;
    }
    }
    if (portal && r->status == TOD_WORLD_OK) {
        lex_position p = own.found ? own : centroid.found ? centroid : first;
        tod_world_lex_portal *rec = &lex->scene.portals[portal_index];
        *rec = (tod_world_lex_portal){.x = p.x, .y = p.y, .alt_state = alt};
        portal_text(rec->script, props.script);
        portal_text(rec->name, props.name);
        span portal_name = local_property(&props, "PORTALNAME");
        span dest_level = local_property(&props, "DestLevel");
        span dest_point = local_property(&props, "DestPointName");
        portal_text(rec->portal_name, portal_name);
        portal_text(rec->dest_level, dest_level.len ? dest_level :
                    local_property(&props, "PORTALLEVEL"));
        portal_text(rec->dest_point, dest_point.len ? dest_point : portal_name);
    }
    return own.found ? own : first;
}

int32_t tod_world_lex_eval_sort_y(const tod_world_lex *lex, int32_t sort_group,
                                  int32_t world_x, int32_t fallback_y)
{
    if (!lex || sort_group < 0 || (size_t)sort_group >= lex->sort_group_count)
        return fallback_y;
    const tod_world_lex_sort_group *g = &lex->sort_groups[sort_group];
    if (!g->vert_count || (size_t)g->vert_offset + g->vert_count > lex->sort_vert_count)
        return fallback_y;
    const tod_world_lex_vertex *v = &lex->sort_verts[g->vert_offset];
    uint16_t n = g->vert_count;
    if (n == 1)
        return v[0].y;
    if (v[0].x == v[n - 1].x) {
        int32_t max_y = v[0].y;
        for (uint16_t k = 1; k < n; ++k)
            if (v[k].y > max_y)
                max_y = v[k].y;
        return max_y;
    }
    if (world_x <= v[0].x)
        return v[0].y;
    if (world_x >= v[n - 1].x)
        return v[n - 1].y;
    for (uint16_t k = 0; k + 1u < n; ++k) {
        if (v[k].x <= world_x && world_x <= v[k + 1u].x) {
            if (v[k + 1u].x == v[k].x)
                return v[k].y > v[k + 1u].y ? v[k].y : v[k + 1u].y;
            return v[k].y + (int32_t)(((int64_t)(v[k + 1u].y - v[k].y) *
                                       (int64_t)(world_x - v[k].x)) /
                                      (int64_t)(v[k + 1u].x - v[k].x));
        }
    }
    return v[n - 1].y;
}

static bool iso_seg_dist2_le(int32_t px, int32_t py, int32_t x0, int32_t y0,
                             int32_t x1, int32_t y1, int64_t max_r2)
{
    int64_t ax = (int64_t)x0, ay = 2 * (int64_t)y0;
    int64_t bx = (int64_t)x1, by = 2 * (int64_t)y1;
    int64_t sx = bx - ax, sy = by - ay;
    int64_t dx = (int64_t)px - ax, dy = 2 * (int64_t)py - ay;
    int64_t len2 = sx * sx + sy * sy;
    if (len2 == 0)
        return dx * dx + dy * dy <= max_r2;
    int64_t dot = dx * sx + dy * sy;
    if (dot <= 0)
        return dx * dx + dy * dy <= max_r2;
    if (dot >= len2) {
        int64_t ex = (int64_t)px - bx, ey = 2 * (int64_t)py - by;
        return ex * ex + ey * ey <= max_r2;
    }
    int64_t cross = dx * sy - dy * sx;
    if (cross <= 2000000000LL && cross >= -2000000000LL)
        return cross * cross <= max_r2 * len2;
    int64_t cx = ax + (sx * dot) / len2;
    int64_t cy = ay + (sy * dot) / len2;
    int64_t rx = (int64_t)px - cx, ry = 2 * (int64_t)py - cy;
    return rx * rx + ry * ry <= max_r2;
}

static bool ocol_contains_or_edge(const tod_world_lex_ocol *oc, int32_t px, int32_t py)
{
    bool inside = false;
    uint32_t n = oc->vertex_count;
    for (uint32_t i = 0, j = n - 1u; i < n; j = i++) {
        int32_t xi = oc->vertices[i].x, yi = oc->vertices[i].y;
        int32_t xj = oc->vertices[j].x, yj = oc->vertices[j].y;
        if (iso_seg_dist2_le(px, py, xi, yi, xj, yj, 16))
            return true;
        if ((yi > py) != (yj > py)) {
            int64_t dy = (int64_t)yj - (int64_t)yi;
            int64_t lhs = ((int64_t)px - (int64_t)xi) * dy;
            int64_t rhs = ((int64_t)xj - (int64_t)xi) * ((int64_t)py - (int64_t)yi);
            if ((dy > 0 && lhs < rhs) || (dy < 0 && lhs > rhs))
                inside = !inside;
        }
    }
    return inside;
}

bool tod_world_lex_emlt_blocked(const tod_world_lex *lex, const uint64_t *opened_bits,
                                size_t opened_words, int32_t px, int32_t py,
                                int32_t *out_emlt_id)
{
    if (!lex || !lex->ocols)
        return false;
    for (size_t i = 0; i < lex->ocol_count; ++i) {
        const tod_world_lex_ocol *oc = &lex->ocols[i];
        if (oc->emlt_id < 0 || (oc->flags & 1u) == 0u || oc->vertex_count < 2u || !oc->vertices)
            continue;
        bool opened = opened_bits && ((size_t)oc->emlt_id >> 6) < opened_words &&
                      ((opened_bits[(size_t)oc->emlt_id >> 6] & (1ull << ((unsigned)oc->emlt_id & 63u))) != 0);
        if (oc->emlt_state != (opened ? 1u : 0u))
            continue;
        if (oc->vertex_count == 2u) {
            if (px < oc->min_x - 10 || px > oc->max_x + 10 || py < oc->min_y - 6 || py > oc->max_y + 6)
                continue;
            if (iso_seg_dist2_le(px, py, oc->vertices[0].x, oc->vertices[0].y,
                                 oc->vertices[1].x, oc->vertices[1].y, 100)) {
                if (out_emlt_id)
                    *out_emlt_id = oc->emlt_id;
                return true;
            }
        } else {
            if (px < oc->min_x - 4 || px > oc->max_x + 4 || py < oc->min_y - 2 || py > oc->max_y + 2)
                continue;
            if (ocol_contains_or_edge(oc, px, py)) {
                if (out_emlt_id)
                    *out_emlt_id = oc->emlt_id;
                return true;
            }
        }
    }
    return false;
}

void tod_world_lex_free(tod_world_lex *lex)
{
    if (!lex)
        return;
    for (size_t i = 0; i < lex->ocol_count; ++i)
        free(lex->ocols[i].vertices);
    free(lex->ocols);
    free(lex->resources);
    free(lex->sprites);
    free(lex->spawns);
    free(lex->portals);
    free(lex->lights);
    free(lex->links);
    free(lex->grid_cells);
    free(lex->sort_groups);
    free(lex->sort_verts);
    *lex = (tod_world_lex){0};
}

tod_world_status tod_world_lex_open(const void *data, size_t len, tod_world_lex *out)
{
    if (!out || (!data && len))
        return TOD_WORLD_ERR_ARGUMENT;
    if (len > TOD_WORLD_MAX_LEX_BYTES)
        return TOD_WORLD_ERR_LIMIT;
    const uint8_t *b = data;
    if (len < 0x62 || b[0] != 1 || b[1] != 1 || le32(b + 0x5e) != 4)
        return TOD_WORLD_ERR_FORMAT;

    lex_reader lex = {.wire = {data, len, 0x62, TOD_WORLD_OK}};
    reader *r = &lex.wire;
    tod_world_lex *s = &lex.scene;
    s->ref_w = signed32(le32(b + 0x4e));
    s->ref_h = signed32(le32(b + 0x52));
    s->rev = 4;
    read_tag(r, "IRES");
    s->res_count = read32(r);
    if (!require(r, s->res_count <= TOD_WORLD_MAX_LEX_RES, TOD_WORLD_ERR_LIMIT) ||
        !plausible_count(r, s->res_count, 6))
        return r->status;
    if (s->res_count) {
        s->resources = calloc(s->res_count, sizeof(*s->resources));
        if (!s->resources)
            return TOD_WORLD_ERR_NOMEM;
    }
    for (uint32_t i = 0; i < s->res_count && r->status == TOD_WORLD_OK; ++i) {
        tod_world_lex_res *res = &s->resources[i];
        res->kind = read_kind(r);
        span name = read_string(r);
        if (!require(r, name.len != 0, TOD_WORLD_ERR_FORMAT) ||
            !require(r, printable(name, true), TOD_WORLD_ERR_FORMAT))
            break;
        copy_string(res->name, name);
        if (res->kind == TOD_WORLD_RES_RGRA || res->kind == TOD_WORLD_RES_RANI) {
            res->w = read32(r);
            res->h = read32(r);
        }
        if (res->kind == TOD_WORLD_RES_RANI)
            res->frames = read32(r);
    }

    read_tag(r, "IGRL");
    uint32_t links = read32(r);
    if (require(r, links <= TOD_WORLD_MAX_LEX_LINKS, TOD_WORLD_ERR_LIMIT) && plausible_count(r, links, 8)) {
        if (links > 0) {
            s->links = calloc(links, sizeof(*s->links));
            if (!s->links) {
                require(r, false, TOD_WORLD_ERR_NOMEM);
            } else {
                s->link_count = links;
                for (uint32_t i = 0; i < links; ++i) {
                    s->links[i].res_idx = read32(r);
                    s->links[i].pal_idx = read32(r);
                }
            }
        }
    }
    read_tag(r, "IOBJ");
    uint32_t roots = read32(r);
    if (plausible_count(r, roots, 4))
        for (uint32_t i = 0; i < roots && r->status == TOD_WORLD_OK; ++i)
            read_entity(&lex, NULL, 1, false, 0u, -1);

    read_tag(r, "IGRD");
    for (size_t i = 0; i < 4; ++i)
        s->grid_bounds[i] = read_i32(r);
    s->grid_cell_count = read32(r);
    if (require(r, s->grid_cell_count <= TOD_WORLD_MAX_LEX_CELLS, TOD_WORLD_ERR_LIMIT)) {
        size_t rem = len - r->pos;
        size_t n = s->grid_cell_count;
        require(r, rem == n * 5 || rem == n * 6, TOD_WORLD_ERR_FORMAT);
    }
    if (r->status == TOD_WORLD_OK && s->grid_cell_count > 0) {
        size_t n = s->grid_cell_count;
        size_t rem = len - r->pos;
        s->grid_cells = calloc(n, sizeof(*s->grid_cells));
        if (require(r, s->grid_cells != NULL, TOD_WORLD_ERR_NOMEM)) {
            for (size_t i = 0; i < n; ++i) {
                uint16_t u_raw = read16(r);
                uint16_t v_raw = read16(r);
                s->grid_cells[i].u = (int16_t)(u_raw <= INT16_MAX ? (int32_t)u_raw : -1 - (int32_t)(UINT16_MAX - u_raw));
                s->grid_cells[i].v = (int16_t)(v_raw <= INT16_MAX ? (int32_t)v_raw : -1 - (int32_t)(UINT16_MAX - v_raw));
                s->grid_cells[i].link_idx = (rem == n * 6) ? read16(r) : read8(r);
            }
        }
    }
    if (r->status == TOD_WORLD_OK)
        *out = *s;
    else
        tod_world_lex_free(s);
    return r->status;
}

static tod_world_status load_bytes(const tod_vfs *vfs, const char *path, size_t max,
                                   uint8_t **data, size_t *len)
{
    switch (tod_vfs_read_all(vfs, path, max, data, len)) {
    case TOD_VFS_OK: return TOD_WORLD_OK;
    case TOD_VFS_ERR_ARG: return TOD_WORLD_ERR_ARGUMENT;
    case TOD_VFS_ERR_LIMIT: return TOD_WORLD_ERR_LIMIT;
    case TOD_VFS_ERR_NOMEM: return TOD_WORLD_ERR_NOMEM;
    default: return TOD_WORLD_ERR_IO;
    }
}

void tod_world_map_free(tod_world_map *map)
{
    if (map) {
        free(map->rgba);
        *map = (tod_world_map){0};
    }
}

tod_world_status tod_world_map_open(const void *data, size_t len, tod_world_map *out)
{
    if (!out || (!data && len))
        return TOD_WORLD_ERR_ARGUMENT;
    if (len > TOD_WORLD_MAX_MAP_BYTES)
        return TOD_WORLD_ERR_LIMIT;
    if (len < 17u)
        return TOD_WORLD_ERR_FORMAT;

    const uint8_t *bytes = data;
    int32_t ox = signed32(le32(bytes));
    uint32_t cols = le32(bytes + 4u);
    int32_t oy = signed32(le32(bytes + 8u));
    uint32_t rows = le32(bytes + 12u);
    uint8_t bpp = bytes[16];

    if (!cols || cols > TOD_WORLD_MAX_MAP_COLS || !rows || rows > TOD_WORLD_MAX_MAP_ROWS || bpp < 1 || bpp > 8)
        return TOD_WORLD_ERR_FORMAT;

    size_t pal_n = (size_t)1u << bpp;
    size_t tbl_off = 17u + pal_n * 2u;
    size_t tiles = (size_t)cols * rows;
    size_t data_off = tbl_off + tiles * 4u;
    if (data_off > len)
        return TOD_WORLD_ERR_FORMAT;

    uint8_t pal_rgba[256][3];
    for (size_t p = 0; p < pal_n; ++p) {
        uint16_t c = le16(bytes + 17u + p * 2u);
        pal_rgba[p][0] = (uint8_t)(((c >> 11) & 31) * 255 / 31);
        pal_rgba[p][1] = (uint8_t)(((c >> 5) & 63) * 255 / 63);
        pal_rgba[p][2] = (uint8_t)((c & 31) * 255 / 31);
    }

    tod_world_map tmp = {0};
    tmp.width = cols * TOD_WORLD_MAP_TILE;
    tmp.height = rows * TOD_WORLD_MAP_TILE;
    tmp.rgba_size = (size_t)tmp.width * tmp.height * 4u;
    tmp.rgba = calloc(tmp.rgba_size, 1u);
    uint8_t *tile = malloc(40000);
    if (!tmp.rgba || !tile) {
        free(tile);
        tod_world_map_free(&tmp);
        return TOD_WORLD_ERR_NOMEM;
    }

    tmp.tile_origin_x = ox;
    tmp.tile_origin_y = oy;

    for (size_t i = 0; i < tiles; ++i) {
        uint32_t off = le32(bytes + tbl_off + i * 4u);
        if (!off)
            continue;
        if (off < data_off || off >= len) {
            free(tile);
            tod_world_map_free(&tmp);
            return TOD_WORLD_ERR_FORMAT;
        }
        walk_bits bits = {.data = bytes, .len = len, .pos = off, .chunk_end = off};
        if (!walk_decode(&bits, tile, 40000)) {
            free(tile);
            tod_world_map_free(&tmp);
            return TOD_WORLD_ERR_FORMAT;
        }
        size_t tc = i % cols, tr = i / cols;
        for (size_t y = 0; y < 200; ++y) {
            for (size_t x = 0; x < 200; ++x) {
                uint8_t idx = tile[y * TOD_WORLD_MAP_TILE + x];
                if (!idx || idx >= pal_n)
                    continue;
                uint8_t *dst = tmp.rgba + (((tr * TOD_WORLD_MAP_TILE + y) * tmp.width + tc * TOD_WORLD_MAP_TILE + x) * 4u);
                dst[0] = pal_rgba[idx][0];
                dst[1] = pal_rgba[idx][1];
                dst[2] = pal_rgba[idx][2];
                dst[3] = 255;
            }
        }
    }

    free(tile);
    *out = tmp;
    return TOD_WORLD_OK;
}

#define WORLD_VFS_LOADER(type, max) \
    tod_world_status tod_world_##type##_load_vfs(const tod_vfs *vfs, const char *path, \
                                                 tod_world_##type *out) \
    { \
        if (!vfs || !path || !out) \
            return TOD_WORLD_ERR_ARGUMENT; \
        uint8_t *data; \
        size_t len; \
        tod_world_status status = load_bytes(vfs, path, max, &data, &len); \
        if (status == TOD_WORLD_OK) { \
            status = tod_world_##type##_open(data, len, out); \
            free(data); \
        } \
        return status; \
    }

WORLD_VFS_LOADER(ini, TOD_WORLD_MAX_INI_BYTES)
WORLD_VFS_LOADER(stripped, TOD_WORLD_MAX_STRIPPED_BYTES)
WORLD_VFS_LOADER(walk, TOD_WORLD_MAX_WALK_BYTES)
WORLD_VFS_LOADER(lex, TOD_WORLD_MAX_LEX_BYTES)
WORLD_VFS_LOADER(map, TOD_WORLD_MAX_MAP_BYTES)

#undef WORLD_VFS_LOADER

tod_world_status tod_world_rex_load_vfs(const tod_vfs *vfs, const char *path,
                                       bool is_quad_rex, tod_world_rex *out)
{
    if (!vfs || !path || !out)
        return TOD_WORLD_ERR_ARGUMENT;
    uint8_t *data;
    size_t len;
    tod_world_status status = load_bytes(vfs, path, TOD_WORLD_MAX_REX_BYTES, &data, &len);
    if (status != TOD_WORLD_OK)
        return status;
    tod_world_rex rex;
    status = tod_world_rex_open(data, len, is_quad_rex, &rex);
    if (status == TOD_WORLD_OK) {
        rex.owned_data = data;
        *out = rex;
    } else {
        free(data);
    }
    return status;
}
