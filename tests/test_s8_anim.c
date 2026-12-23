/* SPDX-License-Identifier: GPL-3.0-or-later */
#if !defined(__APPLE__)
#define _POSIX_C_SOURCE 200809L
#endif
#ifdef __APPLE__
#ifndef _DARWIN_C_SOURCE
#define _DARWIN_C_SOURCE
#endif
#endif
#include "fmt/s8_anim.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define CHECK(expr) do { \
    if (!(expr)) { \
        fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #expr); \
        exit(EXIT_FAILURE); \
    } \
} while (0)

typedef struct fixture { uint8_t bytes[8192]; size_t len; } fixture;

static void put(fixture *buf, const void *data, size_t len)
{
    CHECK(len <= sizeof buf->bytes - buf->len);
    memcpy(buf->bytes + buf->len, data, len);
    buf->len += len;
}

static void le(fixture *buf, uint32_t value, unsigned width)
{
    for (unsigned i = 0; i < width; ++i) {
        uint8_t byte = (uint8_t)(value >> (8u * i));
        put(buf, &byte, 1);
    }
}

static void string(fixture *buf, const char *value)
{
    size_t len = strlen(value);
    CHECK(len < 255);
    le(buf, (uint32_t)len, 1);
    put(buf, value, len);
}

static void store(fixture *wire, const fixture *raw)
{
    uint32_t last = (uint32_t)raw->len - 1u;
    if (raw->len <= 256u) {
        le(wire, 0x81u, 1);
        le(wire, (last << 8) | last, 2);
    } else {
        le(wire, 0x01u, 1);
        le(wire, (last << 16) | last, 4);
    }
    put(wire, raw->bytes, raw->len);
    le(wire, 0, 1);
}

static fixture character_named(const char *name, const char *dirs, const char *delay,
                               const char *anim, size_t overrides, bool has_directory)
{
    fixture raw = {0}, wire = {0};
    string(&raw, "Character");
    le(&raw, 2, 4);
    string(&raw, "Name"); string(&raw, name);
    string(&raw, "Type"); string(&raw, "Samurai");
    le(&raw, 0, 4); le(&raw, 0, 1); le(&raw, 1, 1);
    string(&raw, "aNIMations");
    le(&raw, 0, 4); le(&raw, 0, 4); le(&raw, 0, 1); le(&raw, 1, 1);
    if (has_directory) {
        string(&raw, "Directory");
        le(&raw, 0, 4);
        le(&raw, 1, 4); string(&raw, "DarkArcher\\"); le(&raw, 1, 1);
    }
    string(&raw, "Palette");
    le(&raw, 0, 4);
    le(&raw, 1, 4); string(&raw, "Characters\\Set.s8\\"); le(&raw, 1, 1);
    for (size_t i = 0; i < overrides; ++i) {
        string(&raw, "Anim");
        le(&raw, 3, 4);
        string(&raw, "Type"); string(&raw, "dEaTh");
        string(&raw, "Dirs"); string(&raw, dirs);
        string(&raw, "Delay"); string(&raw, delay);
        le(&raw, 1, 4); string(&raw, anim); le(&raw, i + 1u < overrides, 1);
    }
    for (size_t i = 0; i < overrides + (has_directory ? 2u : 1u); ++i)
        le(&raw, 0, 1);
    store(&wire, &raw);
    return wire;
}

static fixture character(const char *dirs, const char *delay, const char *anim,
                         size_t overrides)
{
    return character_named("DarkArcher", dirs, delay, anim, overrides, true);
}

static fixture sprite(uint16_t count, uint16_t color5)
{
    fixture buf = {0};
    uint32_t palette_table = 40u + 4u * count;
    uint32_t frame_offset = palette_table + 4u + TOD_S8_PALETTE_BYTES;
    put(&buf, "SPR8v3.1", 8);
    le(&buf, frame_offset + 18u * count, 4);
    le(&buf, 0x00010000u, 4); le(&buf, 0x00010000u, 4);
    le(&buf, 1, 2); le(&buf, count, 2);
    le(&buf, 0, 4); le(&buf, 0, 4);
    le(&buf, palette_table, 4); le(&buf, 40, 4);
    for (unsigned i = 0; i < count; ++i)
        le(&buf, frame_offset + 18u * i, 4);
    le(&buf, palette_table + 4u, 4);
    for (unsigned i = 0; i < TOD_S8_PALETTE_ENTRIES; ++i)
        le(&buf, i == 5 ? color5 : 0u, 2);
    for (unsigned i = 0; i < count; ++i) {
        le(&buf, 0x00010001u, 4);
        le(&buf, 0, 4); le(&buf, 0, 4);
        le(&buf, 0, 2); le(&buf, 1, 2);
        le(&buf, 0, 1); le(&buf, 2, 1);
    }
    return buf;
}

static void entry(fixture *lot, fixture *index, const char *name, const fixture *payload)
{
    string(index, name);
    le(index, (uint32_t)payload->len, 4);
    le(index, (uint32_t)lot->len, 4);
    le(index, TOD_LOT_FLAG_RAW, 4);
    le(index, 0, 4);
    put(lot, payload->bytes, payload->len);
}

static char temp_dir[] = TOD_TEST_TMP_DIR "/s8-anim-XXXXXX";
static char lot_path[sizeof temp_dir + sizeof "/fixtures.lot"];

static void cleanup(void)
{
    remove(lot_path);
    remove(temp_dir);
}

static void write_archive(const fixture *xml)
{
    fixture lot = {0}, index = {0}, pal = sprite(1, 0xf800u), clip = sprite(6, 0x07e0u);
    const fixture broken = {{0}, 1};
    le(&index, 0xbeeffaceu, 4);
    le(&index, 1, 4);
    entry(&lot, &index, "actor.xml.bin", xml);
    le(&index, 1, 4); string(&index, "Characters"); le(&index, 0, 4);
    le(&index, 1, 4); string(&index, "DarkArcher"); le(&index, 0, 4);
    le(&index, 2, 4); string(&index, "Armor0"); le(&index, 0, 4);
    le(&index, 2, 4); string(&index, "Weapon2"); le(&index, 0, 4);
    le(&index, 2, 4); string(&index, "ANIM_Death"); le(&index, 3, 4);
    entry(&lot, &index, "PAL_2.s8", &pal);
    entry(&lot, &index, "clip0004.s8", &clip);
    entry(&lot, &index, "broken.s8", &broken);
    le(&index, 0, 4);
    string(&index, "ANIM_Hit"); le(&index, 1, 4);
    entry(&lot, &index, "armored0012.s8", &clip);
    le(&index, 0, 4);
    string(&index, "Weapon0"); le(&index, 0, 4);
    le(&index, 1, 4); string(&index, "ANIM_Run"); le(&index, 1, 4);
    entry(&lot, &index, "run0000.s8", &clip);
    le(&index, 0, 4);
    string(&index, "Weapon0"); le(&index, 0, 4);
    le(&index, 1, 4); string(&index, "ANIM_Hit"); le(&index, 1, 4);
    entry(&lot, &index, "hit0012.s8", &clip);
    le(&index, 0, 4);
    store(&lot, &index);
    le(&lot, (uint32_t)index.len + 6u, 4);

    CHECK(mkdtemp(temp_dir));
    CHECK(atexit(cleanup) == 0);
    snprintf(lot_path, sizeof lot_path, "%s/fixtures.lot", temp_dir);
    FILE *file = fopen(lot_path, "wb");
    CHECK(file);
    CHECK(fwrite(lot.bytes, 1, lot.len, file) == lot.len);
    CHECK(fclose(file) == 0);
}

static void test_geometry(void)
{
    const int compass[][2] = {{0,-10},{4,-10},{10,-10},{10,-4},{10,0},{10,4},
        {10,10},{4,10},{0,10},{-4,10},{-10,10},{-10,4},{-10,0},{-10,-4},{-10,-10},{-4,-10}};
    for (uint8_t i = 0; i < 16; ++i) {
        CHECK(tod_anim_dir16_from_screen_delta(compass[i][0], compass[i][1], 0) == i);
        if (i % 2u == 0)
            CHECK(tod_anim_dir8_from_screen_delta(compass[i][0], compass[i][1], 0) ==
                  ((i / 2u + 4u) & 7u));
    }
    CHECK(tod_anim_dir8_from_screen_delta(0, 0, 255) == 7);
    CHECK(tod_anim_dir16_from_screen_delta(0, 0, 255) == 15);
    CHECK(tod_anim_dir8_from_screen_delta(INT64_MIN, INT64_MAX, 0) == TOD_DIR8_SW);
    CHECK(tod_anim_dir16_from_screen_delta(INT64_MIN, INT64_MAX, 0) == 10);
    const int64_t boundary_x = 4142LL << 40, boundary_y = 10000LL << 40;
    CHECK(tod_anim_dir8_from_screen_delta(boundary_x, boundary_y, 0) == TOD_DIR8_SE);
    CHECK(tod_anim_dir8_from_screen_delta(boundary_x - 1, boundary_y, 0) == TOD_DIR8_S);
    tod_s8_image image = {.canvas_width = 640, .canvas_height = 480, .offset_x = 5, .offset_y = 9};
    int32_t x, y;
    tod_anim_world_draw_pos(320, 240, &image, &x, &y);
    CHECK(x == 5 && y == 9);
    image.offset_y = 400;
    tod_anim_world_draw_pos(INT32_MIN, INT32_MAX, &image, &x, &y);
    CHECK(x == INT32_MIN && y == INT32_MAX);
}

static void test_slots_and_layout(void)
{
    const char *names[] = {"Archer", "Ninja", "Wizard", "Leader", "Swordsman", "Berserker", "Brick"};
    for (size_t i = 0; i < sizeof names / sizeof names[0]; ++i) {
        const tod_weapon_class classes[] = {TOD_WEAPON_SWORD,
            i < 3 ? TOD_WEAPON_THROWING : i == 3 ? TOD_WEAPON_POLEARM : TOD_WEAPON_DUAL_SWORD,
            i < 5 ? TOD_WEAPON_BOW : TOD_WEAPON_POLEARM, TOD_WEAPON_UNARMED};
        char dark[32];
        snprintf(dark, sizeof dark, "dArK%s", names[i]);
        for (uint8_t j = 0; j < 4; ++j) {
            uint8_t slot = 99;
            CHECK(tod_anim_samurai_weapon_slot(names[i], classes[j], &slot) && slot == j);
            CHECK(tod_anim_samurai_weapon_slot(dark, classes[j], &slot) && slot == j);
        }
    }
    uint8_t slot = 99;
    CHECK(!tod_anim_samurai_weapon_slot("Archer", TOD_WEAPON_POLEARM, &slot) && slot == 99);
    CHECK(!tod_anim_samurai_weapon_slot("Other", TOD_WEAPON_SWORD, &slot) && slot == 99);
    const uint8_t dirs[] = {8, 3, 2, 1};
    const uint16_t steps[] = {14, 30, 30, 209};
    for (size_t i = 0; i < sizeof dirs / sizeof dirs[0]; ++i) {
        uint16_t total = (uint16_t)(dirs[i] * steps[i]), out = 0;
        CHECK(tod_s8_anim_clip_layout(total, dirs[i], &out) == TOD_S8_ANIM_OK && out == steps[i]);
        CHECK(tod_s8_anim_frame_index(total, dirs[i], dirs[i] - 1u, steps[i] - 1u, &out) ==
              TOD_S8_ANIM_OK && out == total - 1u);
        CHECK(tod_s8_anim_frame_index(total, dirs[i], dirs[i], 0, &out) ==
              TOD_S8_ANIM_ERR_ARG && out == total - 1u);
        CHECK(tod_s8_anim_frame_index(total, dirs[i], 0, steps[i], &out) ==
              TOD_S8_ANIM_ERR_ARG && out == total - 1u);
    }
    uint16_t out = 99;
    CHECK(tod_s8_anim_clip_layout(10, 0, &out) == TOD_S8_ANIM_ERR_FORMAT && out == 99);
    CHECK(tod_s8_anim_clip_layout(10, 3, &out) == TOD_S8_ANIM_ERR_FORMAT && out == 99);
    CHECK(tod_s8_anim_clip_layout(10, 17, &out) == TOD_S8_ANIM_ERR_LIMIT && out == 99);
}

static void check_xml(const fixture *xml, tod_s8_anim_status expected, tod_char_anim_spec *spec)
{
    unsigned char before[sizeof *spec];
    memcpy(before, spec, sizeof before);
    tod_xml_doc *doc = NULL;
    CHECK(tod_xml_bin_parse(xml->bytes, xml->len, &doc) == TOD_XML_BIN_OK);
    CHECK(tod_char_anim_from_xml(doc, spec) == expected);
    tod_xml_doc_free(doc);
    if (expected != TOD_S8_ANIM_OK)
        CHECK(memcmp(before, spec, sizeof before) == 0);
}

static void test_metadata_and_vfs(void)
{
    fixture xml = character("3", "1.025", "ANIM_Death\\", 25);
    tod_char_anim_spec spec = {0};
    check_xml(&xml, TOD_S8_ANIM_OK, &spec);
    const tod_char_anim_slot *death = tod_char_anim_find_slot(&spec, "Death");
    CHECK(death && death->delay_milli == 1025 && tod_char_anim_slot_dirs(&spec, death) == 3);
    CHECK(strcmp(spec.directory, "DarkArcher") == 0 && strcmp(death->anim_dir, "ANIM_Death") == 0);
    CHECK(strcmp(spec.palette, "Characters/Set.s8/") == 0);
    CHECK(spec.is_samurai && spec.directions == 8 && spec.slot_count == 6);
    CHECK(spec.melee_attack_frame == 7 && spec.ranged_attack_frame == 7 && spec.spell_cast_frame == 7);
    fixture invalid = character("3", "1.0250", "ANIM_Death", 1);
    check_xml(&invalid, TOD_S8_ANIM_ERR_FORMAT, &spec);
    invalid = character("17", "1.025", "ANIM_Death", 1);
    check_xml(&invalid, TOD_S8_ANIM_ERR_LIMIT, &spec);
    char long_name[65];
    memset(long_name, 'a', 63);
    long_name[63] = '\\';
    long_name[64] = '\0';
    invalid = character_named(long_name, "3", "1.025", "ANIM_Death", 1, true);
    check_xml(&invalid, TOD_S8_ANIM_ERR_LIMIT, &spec);
    tod_char_anim_spec dot_spec = {0};
    fixture dot_name = character_named(".", "3", "1.025", "ANIM_Death", 1, true);
    check_xml(&dot_name, TOD_S8_ANIM_OK, &dot_spec);
    CHECK(strcmp(dot_spec.name, ".") == 0 && strcmp(dot_spec.directory, "DarkArcher") == 0);
    dot_name = character_named(".", "3", "1.025", "ANIM_Death", 1, false);
    check_xml(&dot_name, TOD_S8_ANIM_ERR_FORMAT, &dot_spec);
    const char *invalid_paths[] = {
        "a\\..\\b", "a/./b", "a//b", "a/\\", "\\a", "a\tb", "NotAnim", "ANIM_Death/Sub"
    };
    for (size_t i = 0; i < sizeof invalid_paths / sizeof invalid_paths[0]; ++i) {
        invalid = character("3", "1.025", invalid_paths[i], 1);
        check_xml(&invalid, TOD_S8_ANIM_ERR_FORMAT, &spec);
    }
    tod_char_anim_spec bad_type = spec;
    memset(bad_type.slots[0].type, 'a', sizeof bad_type.slots[0].type);
    CHECK(tod_char_anim_find_slot(&bad_type, "Attack") == NULL);
    CHECK(tod_char_anim_find_slot(&bad_type, "Death") == &bad_type.slots[1]);

    write_archive(&xml);
    tod_vfs *vfs = NULL;
    CHECK(tod_vfs_init(&vfs) == TOD_VFS_OK);
    CHECK(tod_vfs_mount_lot(vfs, lot_path, NULL) == TOD_VFS_OK);
    CHECK(tod_char_anim_load_vfs(vfs, "actor.xml.bin", &spec) == TOD_S8_ANIM_OK);
    unsigned char before[sizeof spec];
    memcpy(before, &spec, sizeof before);
    CHECK(tod_char_anim_load_vfs(vfs, "missing.xml.bin", &spec) == TOD_S8_ANIM_ERR_NOT_FOUND);
    CHECK(memcmp(before, &spec, sizeof before) == 0);

    char path[128];
    CHECK(tod_char_anim_resolve_s8_vfs(vfs, &spec, "Death", 2, 2, path, sizeof path) == TOD_S8_ANIM_OK);
    CHECK(strcmp(path, "Characters/DarkArcher/Armor0/Weapon2/ANIM_Death/clip0004.s8") == 0);
    tod_s8 *s8 = NULL;
    CHECK(tod_s8_load_vfs(vfs, path, &s8) == TOD_S8_OK && tod_s8_frame_count(s8) == 6);
    tod_s8_free(s8);
    CHECK(tod_char_anim_resolve_s8_vfs(vfs, &spec, "Hit", 2, 2, path, sizeof path) == TOD_S8_ANIM_OK);
    CHECK(strcmp(path, "Characters/DarkArcher/Armor0/Weapon2/ANIM_Hit/armored0012.s8") == 0);
    CHECK(tod_char_anim_resolve_s8_vfs(vfs, &spec, "Run", 2, 2, path, sizeof path) == TOD_S8_ANIM_OK);
    CHECK(strcmp(path, "Characters/DarkArcher/Armor0/Weapon0/ANIM_Run/run0000.s8") == 0);
    tod_char_anim_spec npc = spec;
    npc.is_samurai = false;
    CHECK(tod_char_anim_resolve_s8_vfs(vfs, &npc, "Hit", 2, 2, path, sizeof path) == TOD_S8_ANIM_OK);
    CHECK(strcmp(path, "Characters/DarkArcher/Weapon0/ANIM_Hit/hit0012.s8") == 0);
    CHECK(tod_char_anim_resolve_s8_vfs(vfs, &npc, "Death", 2, 2, path, sizeof path) == TOD_S8_ANIM_OK);
    CHECK(strcmp(path, "Characters/DarkArcher/Armor0/Weapon2/ANIM_Death/clip0004.s8") == 0);
    strcpy(path, "untouched");
    CHECK(tod_char_anim_resolve_s8_vfs(vfs, &spec, "Death", 2, 2, path, 1) == TOD_S8_ANIM_ERR_LIMIT);
    CHECK(tod_char_anim_resolve_s8_vfs(vfs, &spec, "Missing", 2, 2, path, sizeof path) ==
          TOD_S8_ANIM_ERR_NOT_FOUND);
    tod_char_anim_spec bad = spec;
    strcpy(bad.directory, "../DarkArcher");
    CHECK(tod_char_anim_resolve_s8_vfs(vfs, &bad, "Death", 2, 2, path, sizeof path) == TOD_S8_ANIM_ERR_FORMAT);
    memset(bad.directory, 'a', sizeof bad.directory);
    CHECK(tod_char_anim_resolve_s8_vfs(vfs, &bad, "Death", 2, 2, path, sizeof path) == TOD_S8_ANIM_ERR_FORMAT);
    CHECK(strcmp(path, "untouched") == 0);

    tod_s8_palette pal, direct;
    CHECK(tod_char_anim_resolve_palette_vfs(vfs, "Characters/DarkArcher/Armor0/Weapon2/ANIM_Death",
                                           &pal) == TOD_S8_ANIM_OK && pal.rgb565[5] == 0xf800);
    CHECK(tod_char_anim_resolve_palette_vfs(vfs, "characters\\darkarcher\\armor0\\weapon2\\anim_death\\pal_2.S8",
                                           &direct) == TOD_S8_ANIM_OK);
    CHECK(memcmp(pal.rgb565, direct.rgb565, sizeof pal.rgb565) == 0);
    CHECK(tod_char_anim_resolve_palette_vfs(vfs, "Characters/DarkArcher/Armor0/Weapon2/ANIM_Death/broken.s8",
                                           &direct) == TOD_S8_ANIM_ERR_S8);
    CHECK(tod_char_anim_resolve_palette_vfs(vfs, "missing.s8", &direct) == TOD_S8_ANIM_ERR_NOT_FOUND);
    CHECK(tod_char_anim_resolve_palette_vfs(vfs, "C:pal.s8", &direct) == TOD_S8_ANIM_ERR_FORMAT);
    CHECK(memcmp(pal.rgb565, direct.rgb565, sizeof pal.rgb565) == 0);
    tod_vfs_shutdown(vfs);
}

int main(void)
{
    test_geometry();
    test_slots_and_layout();
    test_metadata_and_vfs();
    return 0;
}
