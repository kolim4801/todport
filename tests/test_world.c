/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "fmt/world.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(test) do { \
    if (!(test)) { \
        fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #test); \
        exit(EXIT_FAILURE); \
    } \
} while (0)
#define ERROR(out, call, status) do { \
    unsigned char before[sizeof(out)]; \
    memcpy(before, &(out), sizeof(out)); \
    CHECK((call) == (status)); \
    CHECK(memcmp(before, &(out), sizeof(out)) == 0); \
} while (0)

typedef struct bytes {
    uint8_t data[8192];
    size_t len;
} bytes;

static void append(bytes *b, const void *p, size_t n)
{
    CHECK(n <= sizeof(b->data) - b->len);
    memcpy(b->data + b->len, p, n);
    b->len += n;
}

static void patch(bytes *b, size_t off, uint32_t n, unsigned width)
{
    CHECK(off <= b->len && width <= b->len - off);
    for (unsigned i = 0; i < width; ++i)
        b->data[off + i] = (uint8_t)(n >> (8 * i));
}

static void put(bytes *b, uint32_t n, unsigned width)
{
    static const uint8_t zero[4] = {0};
    append(b, zero, width);
    patch(b, b->len - width, n, width);
}

static void u32(bytes *b, uint32_t n) { put(b, n, 4); }
static void tag(bytes *b, const char *s) { append(b, s, 4); }
static void string(bytes *b, const char *s)
{
    size_t n = strlen(s);
    CHECK(n <= 255);
    put(b, (uint32_t)n, 1);
    append(b, s, n);
}

static bytes ini_fixture(void)
{
    static const char data[] = " \t# comment\r\n\t \r\n"
                               " Keep , A\\B/ , lex , fur , , 255 , 31 , The Keep \r\n";
    bytes b = {0};
    append(&b, data, sizeof(data) - 1);
    return b;
}

static void test_ini(bytes b)
{
    tod_world_ini ini = {0}, guard = {.level_count = 99};
    CHECK(tod_world_ini_open(b.data, b.len, &ini) == TOD_WORLD_OK);
    CHECK(ini.level_count == 1);
    const tod_world_level_info *l = tod_world_ini_find(&ini, "kEeP");
    CHECK(l && strcmp(l->level_dir, "A/B") == 0 && !*l->music_path);
    CHECK(strcmp(l->lex_prefix, "lex") == 0 && strcmp(l->fur_prefix, "fur") == 0);
    CHECK(l->ambient_light == 255 && l->env_type == 31 && strcmp(l->display_name, "The Keep") == 0);
    tod_world_ini_free(&ini);
    static const char *const fields[] = {"A\\B/", "lex", "255", "31", ", The"};
    static const char *const edits[] = {"A/..", "a/b", "256", "32", "  The"};
    for (size_t i = 0; i < sizeof(fields) / sizeof(*fields); ++i) {
        bytes bad = b;
        char *p = strstr((char *)bad.data, fields[i]);
        CHECK(p && strlen(fields[i]) == strlen(edits[i]));
        memcpy(p, edits[i], strlen(edits[i]));
        ERROR(guard, tod_world_ini_open(bad.data, bad.len, &guard), TOD_WORLD_ERR_FORMAT);
    }
    ERROR(guard, tod_world_ini_open(b.data, TOD_WORLD_MAX_INI_BYTES + 1u, &guard), TOD_WORLD_ERR_LIMIT);
}

static bytes stripped_fixture(void)
{
    bytes b = {0};
    u32(&b, 0); u32(&b, 1); string(&b, "Gate");
    u32(&b, (uint32_t)-7); u32(&b, 12);
    const uint32_t trailer[] = {0, 0, 10, 20, (uint32_t)-1, 4, (uint32_t)-4, (uint32_t)-1, 1, 2, 3, 4};
    for (size_t i = 0; i < sizeof(trailer) / sizeof(*trailer); ++i)
        u32(&b, trailer[i]);
    return b;
}

static void test_stripped(bytes b)
{
    tod_world_stripped s = {0}, guard = {.version = 99};
    CHECK(tod_world_stripped_open(b.data, b.len, &s) == TOD_WORLD_OK);
    const tod_world_point *p = tod_world_stripped_find(&s, "gAtE");
    CHECK(s.point_count == 1 && p && p->world_x == -7 && p->world_y == 12);
    CHECK(s.px_bbox[3] == 20 && s.uv_bbox[0] == -1 && s.stats[3] == 4);
    tod_world_stripped_free(&s);
    b.data[0] = 1;
    ERROR(guard, tod_world_stripped_open(b.data, b.len, &guard), TOD_WORLD_ERR_FORMAT);
    b.data[0] = 0;
    ERROR(guard, tod_world_stripped_open(b.data, b.len - 1, &guard), TOD_WORLD_ERR_FORMAT);
    ERROR(guard, tod_world_stripped_open(b.data, b.len + 1, &guard), TOD_WORLD_ERR_FORMAT);
    patch(&b, b.len - 32, 5, 4);
    ERROR(guard, tod_world_stripped_open(b.data, b.len, &guard), TOD_WORLD_ERR_FORMAT);
    patch(&b, b.len - 32, UINT32_MAX, 4);
    patch(&b, 4, 257, 4);
    ERROR(guard, tod_world_stripped_open(b.data, b.len, &guard), TOD_WORLD_ERR_LIMIT);
}

typedef struct bit_writer { bytes b; unsigned used; } bit_writer;

static void code(bit_writer *w, unsigned value, unsigned width)
{
    for (unsigned i = 0; i < width; ++i) {
        if (w->used == 0)
            put(&w->b, 0, 1);
        w->b.data[w->b.len - 1] |= (uint8_t)(((value >> i) & 1u) << w->used);
        w->used = (w->used + 1) % 8;
    }
}

static bytes walk_fixture(bool long_stream, unsigned header, unsigned first, unsigned after_reset)
{
    bit_writer w = {0};
    code(&w, header, 3);
    if (long_stream) {
        /* Literal-only stream fills the dictionary after code index 3840. */
        for (unsigned i = 0; i <= 3840; ++i) {
            unsigned width = 9u + (i >= 257) + (i >= 769) + (i >= 1793);
            code(&w, i & 255u, width);
        }
        code(&w, after_reset, 9);
    } else {
        code(&w, first, 9);
        code(&w, 256, 9); /* KwKwK emits two copies of the first literal. */
    }
    bytes b = {0};
    u32(&b, 0); u32(&b, long_stream ? 16 : 5); u32(&b, long_stream ? 1921 : 4);
    for (size_t i = 0; i < w.b.len;) {
        size_t n = w.b.len - i;
        if (n > 2) n = long_stream && n > 251 ? 251 : 2;
        put(&b, (uint32_t)n - 1, 1);
        append(&b, w.b.data + i, n);
        i += n;
    }
    return b;
}

static void test_walk(bytes b)
{
    tod_world_walk w = {0}, guard = {.width = 99};
    CHECK(tod_world_walk_open(b.data, b.len, &w) == TOD_WORLD_OK);
    CHECK(w.grid_bytes == 3 && w.row_stride == 1 && w.grid[2] == 1);
    CHECK(tod_world_walk_blocked(&w, 3, 1) && !tod_world_walk_blocked(&w, 0, 1));
    CHECK(tod_world_walk_blocked(&w, -1, 0) && tod_world_walk_blocked(&w, 5, 0));
    tod_world_stripped s = {.uv_bbox = {-1, 4, -4, -1}};
    int32_t gx = -1, gy = -1;
    tod_world_walk_world_to_cell(&w, &s, -1663, 768, &gx, &gy);
    CHECK(gx == 0 && gy == 0 && tod_world_walk_world_blocked(&w, &s, -1663, 768));
    CHECK(!tod_world_walk_world_blocked(&w, &s, -1647, 760));
    CHECK(tod_world_walk_world_blocked(&w, &s, -1665, 768));
    tod_world_walk_free(&w);
    bytes bad = walk_fixture(false, 6, 1, 0);
    ERROR(guard, tod_world_walk_open(bad.data, bad.len, &guard), TOD_WORLD_ERR_FORMAT);
    bad = walk_fixture(false, 7, 256, 0);
    ERROR(guard, tod_world_walk_open(bad.data, bad.len, &guard), TOD_WORLD_ERR_FORMAT);
    patch(&b, 8, 3, 4);
    ERROR(guard, tod_world_walk_open(b.data, b.len, &guard), TOD_WORLD_ERR_FORMAT);
    b = walk_fixture(true, 7, 0, 123);
    CHECK(tod_world_walk_open(b.data, b.len, &w) == TOD_WORLD_OK && w.grid_bytes == 3842);
    for (size_t i = 0; i <= 3840; ++i) CHECK(w.grid[i] == (uint8_t)i);
    CHECK(w.grid[3841] == 123);
    tod_world_walk_free(&w);
    bad = walk_fixture(true, 7, 0, 256);
    ERROR(guard, tod_world_walk_open(bad.data, bad.len, &guard), TOD_WORLD_ERR_FORMAT);
}

static bytes sprite(bool trim, bool palette)
{
    bytes b = {.len = palette ? 560 : 44};
    unsigned width = trim ? 1 : 2;
    memcpy(b.data, "SPR8v3.1", 8);
    patch(&b, 14, 1, 2); patch(&b, 18, width, 2);
    patch(&b, 20, palette, 2); patch(&b, 22, 1, 2);
    patch(&b, 32, 44, 4); patch(&b, 36, 40, 4); patch(&b, 40, (uint32_t)b.len, 4);
    if (palette) { patch(&b, 44, 48, 4); patch(&b, 50, 0x1234, 2); }
    put(&b, width, 2); put(&b, 1, 2); put(&b, 0, 2); put(&b, 1, 2);
    put(&b, 0, 2); put(&b, width, 2); put(&b, 0, 2); put(&b, palette, 2);
    put(&b, 0, 1); put(&b, 5, 1); put(&b, 1, 1); /* mode 0, alpha opcode, index */
    if (!trim) put(&b, 4, 1);
    put(&b, 2, 1);
    if (trim) put(&b, 0, 1);
    patch(&b, 8, (uint32_t)b.len, 4);
    return b;
}

static bytes rex_fixture(bool quad)
{
    static const char *const tags[] = {"RGRA", "RPLT", "RPLT", "RSND"};
    static const char *const names[] = {"Tile\\One.S8", "raw", "embedded", "sound"};
    bytes payloads[] = {sprite(!quad, false), {.data = {0x78, 0x56}, .len = 512},
                        sprite(false, true), {.data = "RIFF", .len = 12}};
    bytes b = {0};
    size_t offsets[4];
    tag(&b, "IRES"); u32(&b, 4);
    for (size_t i = 0; i < 4; ++i) {
        tag(&b, tags[i]); string(&b, names[i]);
        if (quad && !i) { u32(&b, 2); u32(&b, 3); u32(&b, 4); u32(&b, 5); }
        offsets[i] = b.len;
        u32(&b, 0);
    }
    for (size_t i = 0; i < 4; ++i) {
        patch(&b, offsets[i], (uint32_t)b.len, 4);
        tag(&b, tags[i]); u32(&b, (uint32_t)payloads[i].len);
        append(&b, payloads[i].data, payloads[i].len);
    }
    return b;
}

static void test_rex(bytes b, bool quad)
{
    tod_world_rex rex = {0}, guard = {.entry_count = 99};
    CHECK(tod_world_rex_open(b.data, b.len, quad, &rex) == TOD_WORLD_OK);
    const tod_world_rex_entry *e = tod_world_rex_find(&rex, "tILE/one.s8");
    CHECK(e && tod_world_rex_find(&rex, "TILE\\ONE.S8") == e && !rex.owned_data);
    if (quad) CHECK(e->meta[0] == 2 && e->meta[1] == 3 && e->meta[2] == 4 && e->meta[3] == 5);
    CHECK((e->payload_size & 1u) && (e->payload[e->payload_size - 1] == 0) == !quad);
    tod_s8 *s8 = NULL;
    CHECK(tod_world_rex_open_s8(e, &s8) == TOD_WORLD_OK);
    CHECK(tod_s8_flags(s8) == TOD_S8_FLAG_ALPHA_OP);
    tod_s8_free(s8);
    tod_s8_palette pal;
    CHECK(tod_world_rex_get_palette(tod_world_rex_find(&rex, "raw"), &pal) == TOD_WORLD_OK);
    CHECK(pal.rgb565[0] == 0x5678);
    CHECK(tod_world_rex_get_palette(tod_world_rex_find(&rex, "embedded"), &pal) == TOD_WORLD_OK);
    CHECK(pal.rgb565[1] == 0x1234);
    const tod_world_rex_entry *sound = tod_world_rex_find(&rex, "sound");
    CHECK(sound && sound->kind == TOD_WORLD_RES_RSND && memcmp(sound->payload, "RIFF", 4) == 0);
    size_t off = e->payload_hdr_offset;
    tod_world_rex_free(&rex);
    b.data[off] = 'X';
    ERROR(guard, tod_world_rex_open(b.data, b.len, quad, &guard), TOD_WORLD_ERR_FORMAT);
    b.data[off] = 'R';
    patch(&b, 13 + strlen("Tile\\One.S8") + (quad ? 16u : 0u), 8, 4);
    ERROR(guard, tod_world_rex_open(b.data, b.len, quad, &guard), TOD_WORLD_ERR_FORMAT);
}

static void props(bytes *b, const char *script, const char *name,
                  const char *key, const char *value)
{
    string(b, script); u32(b, key != NULL);
    if (key) { string(b, key); string(b, value); }
    string(b, name);
}

static bytes lex_fixture(void)
{
    bytes b = {.data = {1, 1}, .len = 0x62};
    patch(&b, 0x5e, 4, 4);
    tag(&b, "IRES"); u32(&b, 1);
    tag(&b, "RGRA"); string(&b, "Tile #1"); u32(&b, 1); u32(&b, 1);
    tag(&b, "IGRL"); u32(&b, 1); u32(&b, UINT32_MAX); u32(&b, 0);
    tag(&b, "IOBJ"); u32(&b, 1);
    tag(&b, "EGRP"); props(&b, "", "", "ParentKey", "\"NextLevel\"");
    put(&b, 0, 2); u32(&b, 1);
    tag(&b, "EMLT"); props(&b, "", "", NULL, NULL); put(&b, 0, 2); u32(&b, 3);
    for (unsigned i = 0; i < 2; ++i) {
        tag(&b, "ESRT"); props(&b, "", "", NULL, NULL);
        put(&b, 0, 2); put(&b, i == 0, 1);
        if (!i) { u32(&b, 8); u32(&b, 30); }
        u32(&b, 1);
        tag(&b, i ? "EANI" : "EGRA"); u32(&b, 4); u32(&b, 5);
        props(&b, "", "", NULL, NULL);
        put(&b, 0, 2); u32(&b, 0); u32(&b, UINT32_MAX);
        if (i) { u32(&b, 0); u32(&b, 0); }
        u32(&b, 0); u32(&b, i ? 2 : 0);
        if (i) { u32(&b, 0); u32(&b, 60); u32(&b, 0); u32(&b, 50); }
        put(&b, 0, 1);
    }
    tag(&b, "ECOL"); props(&b, "TriggerStairs", "stairs", "DestLevel", "\"::ParentKey\"");
    put(&b, 0, 3); u32(&b, 1);
    tag(&b, "ECHR"); u32(&b, 99); u32(&b, 88);
    props(&b, "", "", NULL, NULL); put(&b, 3, 1); string(&b, "NPC #1");
    u32(&b, 1); tag(&b, "OCOL"); u32(&b, 2);
    u32(&b, 2); u32(&b, 4); u32(&b, 6); u32(&b, 8); u32(&b, 7);
    tag(&b, "IGRD");
    for (unsigned i = 0; i < 4; ++i) u32(&b, i);
    u32(&b, 1); u32(&b, 0); put(&b, 0, 1);
    return b;
}

static void test_lex(bytes b)
{
    tod_world_lex s = {0}, guard = {.rev = 99};
    CHECK(tod_world_lex_open(b.data, b.len, &s) == TOD_WORLD_OK);
    CHECK(s.res_count == 1 && strcmp(s.resources[0].name, "Tile #1") == 0);
    CHECK(s.sprite_count == 2 && s.grid_cell_count == 1);
    CHECK(!s.sprites[0].alt_state && !s.sprites[0].is_anim && s.sprites[0].pal_idx == UINT32_MAX);
    CHECK(s.sprites[0].in_sortable && s.sprites[0].sort_y == 30);
    CHECK(s.sprites[1].alt_state && s.sprites[1].is_anim);
    CHECK(s.sprites[1].in_sortable && s.sprites[1].sort_y == 60);
    CHECK(s.link_count == 1 && s.links[0].res_idx == UINT32_MAX && s.links[0].pal_idx == 0);
    CHECK(s.grid_cells && s.grid_cells[0].u == 0 && s.grid_cells[0].v == 0 && s.grid_cells[0].link_idx == 0);
    CHECK(s.light_count == 0 && !s.sprites[1].loop_anim);
    CHECK(s.ocol_count == 1 && s.ocols[0].flags == 7 && s.ocols[0].vertices[1].y == 8);
    CHECK(s.spawn_count == 1 && s.spawns[0].alt_state && s.spawns[0].x == 99);
    CHECK(strcmp(s.spawns[0].char_or_group_id, "NPC #1") == 0);
    const tod_world_lex_portal *p = s.portals;
    CHECK(s.portal_count == 1 && p->alt_state && p->x == 4 && p->y == 6);
    CHECK(strcmp(p->script, "TriggerStairs") == 0 && strcmp(p->dest_level, "NextLevel") == 0);
    tod_world_lex_free(&s);
    put(&b, 0, 1);
    CHECK(tod_world_lex_open(b.data, b.len, &s) == TOD_WORLD_OK);
    tod_world_lex_free(&s);
    ERROR(guard, tod_world_lex_open(b.data, b.len + 1, &guard), TOD_WORLD_ERR_FORMAT);
    --b.len;
    b.data[0x5e] = 3;
    ERROR(guard, tod_world_lex_open(b.data, b.len, &guard), TOD_WORLD_ERR_FORMAT);
}

static void test_lex_lighting_grid_loop(void)
{
    bytes b = {.data = {1, 1}, .len = 0x62};
    patch(&b, 0x5e, 4, 4);

    tag(&b, "IRES"); u32(&b, 4);
    tag(&b, "RGRA"); string(&b, "GroundTile"); u32(&b, 1); u32(&b, 1);
    tag(&b, "RGRA"); string(&b, "ANIM_CHEST_4\\CHEST_4_01.S8"); u32(&b, 1); u32(&b, 1);
    tag(&b, "RANI"); string(&b, "LANTERN_01\\LP00.S8"); u32(&b, 1); u32(&b, 1); u32(&b, 4);
    tag(&b, "RANI"); string(&b, "BARREL\\ANIM_SAKE\\SAKE0000.S8"); u32(&b, 1); u32(&b, 1); u32(&b, 4);

    tag(&b, "IGRL"); u32(&b, 1); u32(&b, 0); u32(&b, UINT32_MAX);

    tag(&b, "IOBJ"); u32(&b, 4);

    tag(&b, "ELIT"); u32(&b, 120); u32(&b, 240);
    props(&b, "", "", NULL, NULL);
    u32(&b, 200); u32(&b, 0xff80ffffu);

    tag(&b, "EGRP"); props(&b, "AnimRunLooped", "", NULL, NULL);
    put(&b, 0, 2); u32(&b, 1);
    tag(&b, "EANI"); u32(&b, 0); u32(&b, 0);
    props(&b, "", "", NULL, NULL);
    put(&b, 0, 2); u32(&b, 3); u32(&b, 0); u32(&b, 1); u32(&b, 0);

    tag(&b, "EGRP"); props(&b, "MultistateAutoStep", "", NULL, NULL);
    put(&b, 0, 2); u32(&b, 1);
    tag(&b, "EANI"); u32(&b, 0); u32(&b, 0);
    props(&b, "", "", NULL, NULL);
    put(&b, 0, 2); u32(&b, 2); u32(&b, 0); u32(&b, 1); u32(&b, 0);

    tag(&b, "EANI"); u32(&b, 0); u32(&b, 0);
    props(&b, "", "", NULL, NULL);
    put(&b, 0, 2); u32(&b, 2); u32(&b, 0); u32(&b, 1); u32(&b, 0);

    tag(&b, "IGRD");
    for (unsigned i = 0; i < 4; ++i) u32(&b, i);
    u32(&b, 1); put(&b, (uint8_t)(int16_t)-2, 1); put(&b, (uint8_t)((int16_t)-2 >> 8), 1);
    put(&b, 3, 1); put(&b, 0, 1); put(&b, 0, 1); put(&b, 0, 1);

    tod_world_lex s = {0};
    CHECK(tod_world_lex_open(b.data, b.len, &s) == TOD_WORLD_OK);
    CHECK(s.light_count == 1 && s.lights[0].x == 120 && s.lights[0].y == 240 && s.lights[0].radius == 200 && s.lights[0].rgba == 0xff80ffffu && !s.lights[0].alt_state);
    CHECK(s.link_count == 1 && s.links[0].res_idx == 0 && s.links[0].pal_idx == UINT32_MAX);
    CHECK(s.grid_cell_count == 1 && s.grid_cells && s.grid_cells[0].u == -2 && s.grid_cells[0].v == 3 && s.grid_cells[0].link_idx == 0);
    CHECK(s.sprite_count == 3 && s.sprites[0].loop_anim && !s.sprites[1].loop_anim && s.sprites[2].loop_anim);
    tod_world_lex_free(&s);
}

static void test_map(void)
{
    bytes m = {0};
    u32(&m, 0); u32(&m, 1); u32(&m, 0); u32(&m, 1); put(&m, 5, 1);
    put(&m, 0, 2);
    put(&m, 0xf800, 2);
    for (unsigned i = 0; i < 30; ++i)
        put(&m, 0, 2);
    u32(&m, (uint32_t)m.len + 4);

    bit_writer w = {0};
    code(&w, 7, 3);
    code(&w, 1, 9);
    for (unsigned k = 0; k < 281; ++k)
        code(&w, 256u + k, 9u + ((256u + k) >= 512u));
    code(&w, 351u, 10u);

    for (size_t i = 0; i < w.b.len;) {
        size_t rem = w.b.len - i;
        size_t chunk = rem < 251 ? rem : 251;
        put(&m, (uint32_t)chunk - 1, 1);
        append(&m, w.b.data + i, chunk);
        i += chunk;
    }

    tod_world_map mp = {0};
    CHECK(tod_world_map_open(m.data, m.len, &mp) == TOD_WORLD_OK);
    CHECK(mp.width == 200 && mp.height == 200 && mp.rgba[0] == 255 && mp.rgba[1] == 0 && mp.rgba[2] == 0 && mp.rgba[3] == 255);
    tod_world_map_free(&mp);

    tod_world_map guard = {.width = 99};
    ERROR(guard, tod_world_map_open(m.data, TOD_WORLD_MAX_MAP_BYTES + 1u, &guard), TOD_WORLD_ERR_LIMIT);
    ERROR(guard, tod_world_map_open(m.data, m.len - 1, &guard), TOD_WORLD_ERR_FORMAT);

    bytes bad = m;
    bad.data[16] = 0;
    ERROR(guard, tod_world_map_open(bad.data, bad.len, &guard), TOD_WORLD_ERR_FORMAT);
    bad.data[16] = 9;
    ERROR(guard, tod_world_map_open(bad.data, bad.len, &guard), TOD_WORLD_ERR_FORMAT);

    bad = m;
    patch(&bad, 4, 0, 4);
    ERROR(guard, tod_world_map_open(bad.data, bad.len, &guard), TOD_WORLD_ERR_FORMAT);
}

static const char lot_path[] = TOD_TEST_TMP_DIR "/test_world_fixture.lot";
static void remove_lot(void) { (void)remove(lot_path); }

static void test_vfs(const bytes files[5])
{
    static const char *const names[] = {"world.ini", "map.stripped.sp", "map.walk.sp", "map(FUR).rex", "map.lex"};
    bytes lot = {0}, index = {0};
    u32(&index, 0xbeeffaceu); u32(&index, 5);
    for (size_t i = 0; i < 5; ++i) {
        string(&index, names[i]); u32(&index, (uint32_t)files[i].len);
        u32(&index, (uint32_t)lot.len); u32(&index, TOD_LOT_FLAG_RAW); u32(&index, 0);
        append(&lot, files[i].data, files[i].len);
    }
    u32(&index, 0);
    uint32_t count = (uint32_t)index.len - 1;
    put(&lot, 1, 1); u32(&lot, (count << 16) | count);
    append(&lot, index.data, index.len); put(&lot, 0, 1); u32(&lot, (uint32_t)index.len + 6);

    FILE *f = fopen(lot_path, "wbx");
    CHECK(f);
    if (atexit(remove_lot) != 0) { fclose(f); remove_lot(); CHECK(false); }
    size_t written = fwrite(lot.data, 1, lot.len, f);
    CHECK(fclose(f) == 0 && written == lot.len);
    tod_vfs *vfs = NULL;
    CHECK(tod_vfs_init(&vfs) == TOD_VFS_OK && tod_vfs_mount_lot(vfs, lot_path, NULL) == TOD_VFS_OK);
    tod_world_ini ini; tod_world_stripped stripped; tod_world_walk walk;
    tod_world_rex rex; tod_world_lex lex;
    CHECK(tod_world_ini_load_vfs(vfs, names[0], &ini) == TOD_WORLD_OK && ini.level_count == 1);
    CHECK(tod_world_stripped_load_vfs(vfs, names[1], &stripped) == TOD_WORLD_OK && stripped.point_count == 1);
    CHECK(tod_world_walk_load_vfs(vfs, names[2], &walk) == TOD_WORLD_OK && walk.grid_bytes == 3);
    CHECK(tod_world_rex_load_vfs(vfs, names[3], false, &rex) == TOD_WORLD_OK && rex.owned_data);
    CHECK(tod_world_lex_load_vfs(vfs, names[4], &lex) == TOD_WORLD_OK && lex.portal_count == 1);
    ERROR(ini, tod_world_ini_load_vfs(vfs, "missing", &ini), TOD_WORLD_ERR_IO);
    ERROR(stripped, tod_world_stripped_load_vfs(vfs, names[0], &stripped), TOD_WORLD_ERR_FORMAT);
    ERROR(walk, tod_world_walk_load_vfs(vfs, names[0], &walk), TOD_WORLD_ERR_FORMAT);
    ERROR(rex, tod_world_rex_load_vfs(vfs, names[0], false, &rex), TOD_WORLD_ERR_FORMAT);
    ERROR(lex, tod_world_lex_load_vfs(vfs, names[0], &lex), TOD_WORLD_ERR_FORMAT);
    tod_vfs_shutdown(vfs);
    CHECK(tod_world_rex_find(&rex, "sound")->payload[0] == 'R');
    tod_world_lex_free(&lex); tod_world_rex_free(&rex); tod_world_walk_free(&walk);
    tod_world_stripped_free(&stripped); tod_world_ini_free(&ini);
}

static void test_lex_nested_sort_polyline(void)
{
    bytes b = {.data = {1, 1}, .len = 0x62};
    patch(&b, 0x5e, 4, 4);
    tag(&b, "IRES"); u32(&b, 1);
    tag(&b, "RGRA"); string(&b, "Wall #1"); u32(&b, 100); u32(&b, 200);
    tag(&b, "IGRL"); u32(&b, 0);
    tag(&b, "IOBJ"); u32(&b, 1);
    tag(&b, "ESRT"); props(&b, "", "", NULL, NULL);
    put(&b, 0, 2); put(&b, 0, 1); u32(&b, 2);
    for (int k = 0; k < 2; ++k) {
        tag(&b, "ESRT"); props(&b, "", "", NULL, NULL);
        put(&b, 0, 2); put(&b, 0, 1); u32(&b, 1);
        tag(&b, "EGRA"); u32(&b, (uint32_t)(100 + k * 100)); u32(&b, 100);
        props(&b, "", "", NULL, NULL);
        put(&b, 0, 2); u32(&b, 0); u32(&b, UINT32_MAX);
        u32(&b, 0); u32(&b, 0); put(&b, 0, 1);
    }
    u32(&b, 0);
    u32(&b, 3);
    u32(&b, 100); u32(&b, 300);
    u32(&b, 200); u32(&b, 250);
    u32(&b, 300); u32(&b, 300);
    put(&b, 0, 1);
    tag(&b, "IGRD");
    for (unsigned i = 0; i < 4; ++i) u32(&b, 0);
    u32(&b, 0);

    tod_world_lex lex = {0};
    CHECK(tod_world_lex_open(b.data, b.len, &lex) == TOD_WORLD_OK);
    CHECK(lex.sprite_count == 2 && lex.sort_group_count == 1 && lex.sort_vert_count == 3);
    CHECK(lex.sort_groups[0].vert_offset == 0 && lex.sort_groups[0].vert_count == 3 &&
          lex.sort_groups[0].sort_mode == 0);
    CHECK(lex.sprites[0].in_sortable && lex.sprites[0].sort_group == 0);
    CHECK(lex.sprites[1].in_sortable && lex.sprites[1].sort_group == 0);
    CHECK(tod_world_lex_eval_sort_y(&lex, 0, 80, -1) == 300);
    CHECK(tod_world_lex_eval_sort_y(&lex, 0, 150, -1) == 275);
    CHECK(tod_world_lex_eval_sort_y(&lex, 0, 200, -1) == 250);
    CHECK(tod_world_lex_eval_sort_y(&lex, 0, 250, -1) == 275);
    CHECK(tod_world_lex_eval_sort_y(&lex, 0, 350, -1) == 300);
    tod_world_lex_free(&lex);
}

static void test_lex_emlt_obstacles(void)
{
    bytes b = {.data = {1, 1}, .len = 0x62};
    patch(&b, 0x5e, 4, 4);
    tag(&b, "IRES"); u32(&b, 0);
    tag(&b, "IGRL"); u32(&b, 0);
    tag(&b, "IOBJ"); u32(&b, 4);

    /* EMLT #0: door with closed state (vn=2) and alt open state (vn=2) */
    tag(&b, "EMLT"); props(&b, "", "", NULL, NULL); put(&b, 0, 2); u32(&b, 2);
    tag(&b, "ECOL"); props(&b, "", "", NULL, NULL); put(&b, 0, 3); u32(&b, 0);
    u32(&b, 1); tag(&b, "OCOL"); u32(&b, 2);
    u32(&b, 100); u32(&b, 100); u32(&b, 200); u32(&b, 150); u32(&b, 1);
    tag(&b, "ECOL"); props(&b, "", "", NULL, NULL); put(&b, 0, 3); u32(&b, 0);
    u32(&b, 1); tag(&b, "OCOL"); u32(&b, 2);
    u32(&b, 180); u32(&b, 90); u32(&b, 220); u32(&b, 110); u32(&b, 1);

    /* EMLT #1: solid barricade polygon (vn=4, flags=1) */
    tag(&b, "EMLT"); props(&b, "", "", NULL, NULL); put(&b, 0, 2); u32(&b, 1);
    tag(&b, "ECOL"); props(&b, "", "", NULL, NULL); put(&b, 0, 3); u32(&b, 0);
    u32(&b, 1); tag(&b, "OCOL"); u32(&b, 4);
    u32(&b, 400); u32(&b, 400); u32(&b, 460); u32(&b, 400);
    u32(&b, 460); u32(&b, 440); u32(&b, 400); u32(&b, 440); u32(&b, 1);

    /* EMLT #2: 3-state barricade (j=0 intact, j=1 intermediate OCOL, j=2 broken/empty) */
    tag(&b, "EMLT"); props(&b, "", "", NULL, NULL); put(&b, 0, 2); u32(&b, 3);
    tag(&b, "ECOL"); props(&b, "", "", NULL, NULL); put(&b, 0, 3); u32(&b, 0);
    u32(&b, 1); tag(&b, "OCOL"); u32(&b, 4);
    u32(&b, 800); u32(&b, 800); u32(&b, 860); u32(&b, 800);
    u32(&b, 860); u32(&b, 840); u32(&b, 800); u32(&b, 840); u32(&b, 1);
    tag(&b, "ECOL"); props(&b, "", "", NULL, NULL); put(&b, 0, 3); u32(&b, 0);
    u32(&b, 1); tag(&b, "OCOL"); u32(&b, 4);
    u32(&b, 800); u32(&b, 800); u32(&b, 860); u32(&b, 800);
    u32(&b, 860); u32(&b, 840); u32(&b, 800); u32(&b, 840); u32(&b, 1);
    tag(&b, "ECOL"); props(&b, "", "", NULL, NULL); put(&b, 0, 3); u32(&b, 0);
    u32(&b, 0);

    /* Trigger ECOL outside EMLT (flags=0x04000000): never blocks */
    tag(&b, "ECOL"); props(&b, "", "", NULL, NULL); put(&b, 0, 3); u32(&b, 0);
    u32(&b, 1); tag(&b, "OCOL"); u32(&b, 4);
    u32(&b, 600); u32(&b, 600); u32(&b, 700); u32(&b, 600);
    u32(&b, 700); u32(&b, 700); u32(&b, 600); u32(&b, 700); u32(&b, 0x04000000u);

    tag(&b, "IGRD");
    for (unsigned i = 0; i < 4; ++i) u32(&b, 0);
    u32(&b, 0);

    tod_world_lex lex = {0};
    CHECK(tod_world_lex_open(b.data, b.len, &lex) == TOD_WORLD_OK);
    CHECK(lex.emlt_count == 3 && lex.ocol_count == 6);
    CHECK(lex.ocols[0].emlt_id == 0 && !lex.ocols[0].alt_state && lex.ocols[0].emlt_state == 0);
    CHECK(lex.ocols[1].emlt_id == 0 && lex.ocols[1].alt_state && lex.ocols[1].emlt_state == 1);
    CHECK(lex.ocols[2].emlt_id == 1 && !lex.ocols[2].alt_state && lex.ocols[2].emlt_state == 0);
    CHECK(lex.ocols[3].emlt_id == 2 && lex.ocols[3].emlt_state == 0);
    CHECK(lex.ocols[4].emlt_id == 2 && lex.ocols[4].emlt_state == 2);
    CHECK(lex.ocols[5].emlt_id == -1);

    uint64_t opened = 0;
    int32_t hit = -1;
    CHECK(tod_world_lex_emlt_blocked(&lex, &opened, 1, 150, 125, &hit) && hit == 0);
    CHECK(tod_world_lex_emlt_blocked(&lex, &opened, 1, 430, 420, &hit) && hit == 1);
    CHECK(tod_world_lex_emlt_blocked(&lex, &opened, 1, 830, 820, &hit) && hit == 2);
    CHECK(!tod_world_lex_emlt_blocked(&lex, &opened, 1, 200, 100, NULL));
    CHECK(!tod_world_lex_emlt_blocked(&lex, &opened, 1, 650, 650, NULL));

    opened = 1ull << 0;
    CHECK(!tod_world_lex_emlt_blocked(&lex, &opened, 1, 150, 125, NULL));
    CHECK(tod_world_lex_emlt_blocked(&lex, &opened, 1, 200, 100, &hit) && hit == 0);
    opened |= 1ull << 1;
    CHECK(!tod_world_lex_emlt_blocked(&lex, &opened, 1, 430, 420, NULL));
    opened |= 1ull << 2;
    CHECK(!tod_world_lex_emlt_blocked(&lex, &opened, 1, 830, 820, NULL));
    tod_world_lex_free(&lex);
}

int main(void)
{
    const bytes files[] = {ini_fixture(), stripped_fixture(), walk_fixture(false, 7, 1, 0),
                           rex_fixture(false), lex_fixture()};
    test_ini(files[0]); test_stripped(files[1]); test_walk(files[2]);
    test_rex(files[3], false); test_rex(rex_fixture(true), true);
    test_lex(files[4]); test_lex_lighting_grid_loop(); test_lex_nested_sort_polyline(); test_lex_emlt_obstacles(); test_map(); test_vfs(files);
    return EXIT_SUCCESS;
}
