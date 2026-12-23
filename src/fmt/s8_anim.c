/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "fmt/s8_anim.h"

#include <stdio.h>
#include <string.h>

static unsigned char ascii_lower(unsigned char c)
{
    return c >= 'A' && c <= 'Z' ? (unsigned char)(c + ('a' - 'A')) : c;
}

static bool ci_starts(const char *text, const char *prefix)
{
    while (*prefix != '\0') {
        if (ascii_lower((unsigned char)*text++) != ascii_lower((unsigned char)*prefix++))
            return false;
    }
    return true;
}

static bool ci_eq(const char *a, const char *b)
{
    return a && strlen(a) == strlen(b) && ci_starts(a, b);
}

static bool ci_eq_bounded(const char *query, const char *fixed_buf, size_t cap)
{
    return memchr(fixed_buf, '\0', cap) && ci_eq(query, fixed_buf);
}

static bool ci_ends(const char *text, const char *suffix)
{
    size_t len = strlen(text);
    size_t suffix_len = strlen(suffix);
    return len >= suffix_len && ci_starts(text + len - suffix_len, suffix);
}

static tod_s8_anim_status normalize_path(const char *src, char *dst, size_t cap,
                                         bool allow_empty, bool keep_trailing_slash)
{
    if (!src || (!allow_empty && !*src) || *src == '/' || *src == '\\')
        return TOD_S8_ANIM_ERR_FORMAT;

    size_t segment = 0;
    size_t len = 0;
    for (; src[len]; ++len) {
        unsigned char c = (unsigned char)src[len];
        if (c < 0x20 || c == 0x7f || c == ':')
            return TOD_S8_ANIM_ERR_FORMAT;
        if (c == '/' || c == '\\') {
            size_t segment_len = len - segment;
            if (!segment_len || (src[segment] == '.' &&
                (segment_len == 1 || (segment_len == 2 && src[segment + 1] == '.'))))
                return TOD_S8_ANIM_ERR_FORMAT;
            segment = len + 1;
        }
    }
    size_t segment_len = len - segment;
    if (segment_len && src[segment] == '.' &&
        (segment_len == 1 || (segment_len == 2 && src[segment + 1] == '.')))
        return TOD_S8_ANIM_ERR_FORMAT;
    if (!segment_len && len && !keep_trailing_slash)
        --len;
    if (!len && !allow_empty)
        return TOD_S8_ANIM_ERR_FORMAT;
    if (len >= cap)
        return TOD_S8_ANIM_ERR_LIMIT;
    for (size_t i = 0; i < len; ++i)
        dst[i] = src[i] == '\\' ? '/' : src[i];
    dst[len] = '\0';
    return TOD_S8_ANIM_OK;
}

static bool is_digit(char c)
{
    return c >= '0' && c <= '9';
}

static uint32_t read_digits(const char **cursor, uint32_t max)
{
    uint32_t value = 0;
    while (is_digit(**cursor)) {
        if (value <= max)
            value = value * 10u + (uint32_t)(**cursor - '0');
        ++*cursor;
    }
    return value;
}

static tod_s8_anim_status parse_uint(const char *text, uint32_t min, uint32_t max,
                                     uint32_t *out)
{
    if (!text || !is_digit(*text))
        return TOD_S8_ANIM_ERR_FORMAT;
    uint32_t value = read_digits(&text, max);
    if (*text || value < min)
        return TOD_S8_ANIM_ERR_FORMAT;
    if (value > max)
        return TOD_S8_ANIM_ERR_LIMIT;
    *out = value;
    return TOD_S8_ANIM_OK;
}

static tod_s8_anim_status parse_delay(const char *text, uint32_t *out)
{
    if (!is_digit(*text))
        return TOD_S8_ANIM_ERR_FORMAT;
    uint32_t whole = read_digits(&text, TOD_S8_ANIM_MAX_DELAY_MILLI / 1000u);
    uint32_t fraction = 0;
    if (*text == '.') {
        ++text;
        if (!is_digit(*text))
            return TOD_S8_ANIM_ERR_FORMAT;
        for (uint32_t scale = 100u; scale && is_digit(*text); scale /= 10u)
            fraction += (uint32_t)(*text++ - '0') * scale;
    }
    if (*text)
        return TOD_S8_ANIM_ERR_FORMAT;
    uint32_t millis = whole * 1000u + fraction;
    if (millis > TOD_S8_ANIM_MAX_DELAY_MILLI)
        return TOD_S8_ANIM_ERR_LIMIT;
    *out = millis;
    return TOD_S8_ANIM_OK;
}

const char *tod_s8_anim_status_str(tod_s8_anim_status status)
{
    switch (status) {
    case TOD_S8_ANIM_OK: return "ok";
    case TOD_S8_ANIM_ERR_ARG: return "invalid argument";
    case TOD_S8_ANIM_ERR_FORMAT: return "invalid animation metadata";
    case TOD_S8_ANIM_ERR_LIMIT: return "limit exceeded";
    case TOD_S8_ANIM_ERR_NOT_FOUND: return "not found";
    case TOD_S8_ANIM_ERR_VFS: return "VFS error";
    case TOD_S8_ANIM_ERR_S8: return "S8 error";
    }
    return "unknown animation status";
}

static uint64_t magnitude(int64_t delta)
{
    return delta < 0 ? 0ull - (uint64_t)delta : (uint64_t)delta;
}

static bool mul_u64_u16_ge(uint64_t a, uint16_t ka, uint64_t b, uint16_t kb)
{
    uint64_t a_lo = (uint64_t)(uint32_t)a * ka;
    uint64_t b_lo = (uint64_t)(uint32_t)b * kb;
    uint64_t a_mid = (a >> 32) * ka + (a_lo >> 32);
    uint64_t b_mid = (b >> 32) * kb + (b_lo >> 32);
    uint32_t a_high = (uint32_t)(a_mid >> 32);
    uint32_t b_high = (uint32_t)(b_mid >> 32);
    if (a_high != b_high)
        return a_high > b_high;
    return ((a_mid << 32) | (uint32_t)a_lo) >= ((b_mid << 32) | (uint32_t)b_lo);
}

uint8_t tod_anim_dir8_from_screen_delta(int64_t dx, int64_t dy, uint8_t fallback_dir)
{
    if (!dx && !dy)
        return fallback_dir & 7u;
    uint64_t ax = magnitude(dx), ay = magnitude(dy);
    uint64_t minor = ax < ay ? ax : ay;
    uint64_t major = ax < ay ? ay : ax;
    if (mul_u64_u16_ge(minor, 10000, major, 4142)) {
        if (dy < 0)
            return dx < 0 ? TOD_DIR8_NW : TOD_DIR8_NE;
        return dx < 0 ? TOD_DIR8_SW : TOD_DIR8_SE;
    }
    if (ax > ay)
        return dx < 0 ? TOD_DIR8_W : TOD_DIR8_E;
    return dy < 0 ? TOD_DIR8_N : TOD_DIR8_S;
}

uint8_t tod_anim_dir16_from_screen_delta(int64_t dx, int64_t dy, uint8_t fallback_dir)
{
    if (!dx && !dy)
        return fallback_dir & 15u;
    uint64_t ax = magnitude(dx), ay = magnitude(dy);
    bool horizontal = ax > ay;
    uint64_t major = horizontal ? ax : ay;
    uint64_t minor = horizontal ? ay : ax;
    unsigned offset = 0;
    if (mul_u64_u16_ge(minor, 10000, major, 1989))
        offset = mul_u64_u16_ge(minor, 10000, major, 6682) ? 2u : 1u;
    if (horizontal)
        return (uint8_t)(dx < 0 ? (dy < 0 ? 12u + offset : 12u - offset)
                               : (dy < 0 ? 4u - offset : 4u + offset));
    if (dy < 0)
        return (uint8_t)(dx < 0 ? (16u - offset) & 15u : offset);
    return (uint8_t)(dx < 0 ? 8u + offset : 8u - offset);
}

static int32_t clamp_coord(int64_t coord)
{
    if (coord < INT32_MIN)
        return INT32_MIN;
    if (coord > INT32_MAX)
        return INT32_MAX;
    return (int32_t)coord;
}

void tod_anim_world_draw_pos(int32_t anchor_x, int32_t anchor_y,
                            const tod_s8_image *img, int32_t *out_x, int32_t *out_y)
{
    if (!img || !out_x || !out_y)
        return;
    *out_x = clamp_coord((int64_t)anchor_x + img->offset_x - img->canvas_width / 2u);
    *out_y = clamp_coord((int64_t)anchor_y + img->offset_y - img->canvas_height / 2u);
}

bool tod_anim_samurai_weapon_slot(const char *directory, tod_weapon_class weapon,
                                 uint8_t *out_slot)
{
    if (!directory || !out_slot)
        return false;
    if (ci_starts(directory, "Dark"))
        directory += 4;

    tod_weapon_class slots[] = {
        TOD_WEAPON_SWORD, TOD_WEAPON_THROWING, TOD_WEAPON_BOW, TOD_WEAPON_UNARMED
    };
    if (ci_eq(directory, "Leader")) {
        slots[1] = TOD_WEAPON_POLEARM;
    } else if (ci_eq(directory, "Swordsman")) {
        slots[1] = TOD_WEAPON_DUAL_SWORD;
    } else if (ci_eq(directory, "Berserker") || ci_eq(directory, "Brick")) {
        slots[1] = TOD_WEAPON_DUAL_SWORD;
        slots[2] = TOD_WEAPON_POLEARM;
    } else if (!ci_eq(directory, "Archer") && !ci_eq(directory, "Ninja") &&
               !ci_eq(directory, "Wizard")) {
        return false;
    }
    for (uint8_t i = 0; i < 4u; ++i) {
        if (slots[i] == weapon) {
            *out_slot = i;
            return true;
        }
    }
    return false;
}

tod_s8_anim_status tod_s8_anim_clip_layout(uint16_t total_frames, uint8_t effective_dirs,
                                         uint16_t *out_frames_per_dir)
{
    if (!out_frames_per_dir)
        return TOD_S8_ANIM_ERR_ARG;
    if (effective_dirs > TOD_S8_ANIM_MAX_DIRS)
        return TOD_S8_ANIM_ERR_LIMIT;
    if (!effective_dirs || total_frames < effective_dirs || total_frames % effective_dirs)
        return TOD_S8_ANIM_ERR_FORMAT;
    *out_frames_per_dir = (uint16_t)(total_frames / effective_dirs);
    return TOD_S8_ANIM_OK;
}

tod_s8_anim_status tod_s8_anim_frame_index(uint16_t total_frames, uint8_t effective_dirs,
                                         uint8_t dir_or_variant, uint16_t step,
                                         uint16_t *out_frame_index)
{
    if (!out_frame_index)
        return TOD_S8_ANIM_ERR_ARG;
    uint16_t frames_per_dir;
    tod_s8_anim_status status =
        tod_s8_anim_clip_layout(total_frames, effective_dirs, &frames_per_dir);
    if (status != TOD_S8_ANIM_OK)
        return status;
    if (dir_or_variant >= effective_dirs || step >= frames_per_dir)
        return TOD_S8_ANIM_ERR_ARG;
    *out_frame_index = (uint16_t)(dir_or_variant * frames_per_dir + step);
    return TOD_S8_ANIM_OK;
}

static size_t slot_index(const tod_char_anim_spec *spec, const char *action_type)
{
    size_t i = 0;
    while (i < spec->slot_count &&
           !ci_eq_bounded(action_type, spec->slots[i].type, sizeof spec->slots[i].type))
        ++i;
    return i;
}

const tod_char_anim_slot *tod_char_anim_find_slot(const tod_char_anim_spec *spec,
                                                const char *action_type)
{
    if (!spec || !action_type || spec->slot_count > TOD_CHAR_ANIM_MAX_SLOTS)
        return NULL;
    size_t i = slot_index(spec, action_type);
    return i < spec->slot_count ? &spec->slots[i] : NULL;
}

uint8_t tod_char_anim_slot_dirs(const tod_char_anim_spec *spec, const tod_char_anim_slot *slot)
{
    if (!spec || !slot)
        return 0;
    return slot->dirs ? slot->dirs : spec->directions;
}

static bool is_metadata_leaf(const tod_xml_doc *doc, uint32_t node)
{
    return tod_xml_node_first_child(doc, node) == TOD_XML_BIN_NO_INDEX &&
           tod_xml_node_text_count(doc, node) <= 1;
}

static bool is_anim_dir(const char *anim_dir)
{
    return ci_starts(anim_dir, "ANIM_") && anim_dir[5] != '\0' && !strchr(anim_dir, '/');
}

static tod_s8_anim_status apply_slot(const tod_xml_doc *doc, uint32_t node,
                                     tod_char_anim_spec *spec)
{
    if (!is_metadata_leaf(doc, node))
        return TOD_S8_ANIM_ERR_FORMAT;
    const char *type = tod_xml_node_attr(doc, node, "Type");
    if (!type || !*type)
        return TOD_S8_ANIM_ERR_FORMAT;
    size_t len = strlen(type);
    if (len >= TOD_CHAR_ANIM_NAME_MAX)
        return TOD_S8_ANIM_ERR_LIMIT;
    size_t index = slot_index(spec, type);
    if (index >= TOD_CHAR_ANIM_MAX_SLOTS)
        return TOD_S8_ANIM_ERR_LIMIT;
    tod_char_anim_slot *slot = &spec->slots[index];
    memcpy(slot->type, type, len + 1u);
    tod_s8_anim_status status = normalize_path(tod_xml_node_text(doc, node), slot->anim_dir,
                                               sizeof slot->anim_dir, false, false);
    if (status != TOD_S8_ANIM_OK)
        return status;
    if (!is_anim_dir(slot->anim_dir))
        return TOD_S8_ANIM_ERR_FORMAT;

    const char *dirs = tod_xml_node_attr(doc, node, "Dirs");
    if (dirs) {
        uint32_t value;
        status = parse_uint(dirs, 1, TOD_S8_ANIM_MAX_DIRS, &value);
        if (status != TOD_S8_ANIM_OK)
            return status;
        slot->dirs = (uint8_t)value;
    }
    const char *delay = tod_xml_node_attr(doc, node, "Delay");
    if (delay) {
        status = parse_delay(delay, &slot->delay_milli);
        if (status != TOD_S8_ANIM_OK)
            return status;
    }
    const char *shadow = tod_xml_node_attr(doc, node, "Shadow");
    if (shadow) {
        if (strcmp(shadow, "0") != 0 && strcmp(shadow, "1") != 0)
            return TOD_S8_ANIM_ERR_FORMAT;
        slot->shadow = *shadow == '1';
    }
    const char *palette = tod_xml_node_attr(doc, node, "Palette");
    if (palette) {
        status = normalize_path(palette, slot->palette, sizeof slot->palette, true, true);
        if (status != TOD_S8_ANIM_OK)
            return status;
    }
    const char *sound = tod_xml_node_attr(doc, node, "Sound");
    if (sound) {
        status = normalize_path(sound, slot->sound, sizeof slot->sound, true, false);
        if (status != TOD_S8_ANIM_OK)
            return status;
    }
    if (index == spec->slot_count)
        ++spec->slot_count;
    return TOD_S8_ANIM_OK;
}

static tod_s8_anim_status apply_metadata(const tod_xml_doc *doc, uint32_t animations,
                                         tod_char_anim_spec *spec, bool *has_directory)
{
    for (uint32_t node = tod_xml_node_first_child(doc, animations);
         node != TOD_XML_BIN_NO_INDEX; node = tod_xml_node_next_sibling(doc, node)) {
        const char *tag = tod_xml_node_name(doc, node);
        const char *value = tod_xml_node_text(doc, node);
        tod_s8_anim_status status = TOD_S8_ANIM_OK;
        if (ci_eq(tag, "Directory")) {
            if (!is_metadata_leaf(doc, node))
                return TOD_S8_ANIM_ERR_FORMAT;
            status = normalize_path(value, spec->directory, sizeof spec->directory, false, false);
            *has_directory = true;
        } else if (ci_eq(tag, "Palette")) {
            if (!is_metadata_leaf(doc, node))
                return TOD_S8_ANIM_ERR_FORMAT;
            status = normalize_path(value ? value : "", spec->palette, sizeof spec->palette, true, true);
        } else if (ci_eq(tag, "Directions")) {
            if (!is_metadata_leaf(doc, node))
                return TOD_S8_ANIM_ERR_FORMAT;
            uint32_t dirs;
            status = parse_uint(value, 1, TOD_S8_ANIM_MAX_DIRS, &dirs);
            if (status == TOD_S8_ANIM_OK)
                spec->directions = (uint8_t)dirs;
        } else if (ci_eq(tag, "Anim")) {
            status = apply_slot(doc, node, spec);
        } else {
            uint16_t *frame = NULL;
            if (ci_eq(tag, "MeleeAttackFrame"))
                frame = &spec->melee_attack_frame;
            else if (ci_eq(tag, "RangedAttackFrame"))
                frame = &spec->ranged_attack_frame;
            else if (ci_eq(tag, "SpellCastFrame"))
                frame = &spec->spell_cast_frame;
            if (frame) {
                if (!is_metadata_leaf(doc, node))
                    return TOD_S8_ANIM_ERR_FORMAT;
                uint32_t number;
                status = parse_uint(value, 0, UINT16_MAX, &number);
                if (status == TOD_S8_ANIM_OK)
                    *frame = (uint16_t)number;
            }
        }
        if (status != TOD_S8_ANIM_OK)
            return status;
    }
    return TOD_S8_ANIM_OK;
}

tod_s8_anim_status tod_char_anim_from_xml(const tod_xml_doc *doc, tod_char_anim_spec *out_spec)
{
    if (!doc || !out_spec)
        return TOD_S8_ANIM_ERR_ARG;
    uint32_t root = tod_xml_doc_root(doc);
    if (!ci_eq(tod_xml_node_name(doc, root), "Character"))
        return TOD_S8_ANIM_ERR_FORMAT;
    const char *name = tod_xml_node_attr(doc, root, "Name");
    const char *type = tod_xml_node_attr(doc, root, "Type");
    bool samurai = ci_eq(type, "Samurai");
    if ((!samurai && !ci_eq(type, "NPC")) || !name || !*name)
        return TOD_S8_ANIM_ERR_FORMAT;
    size_t len = strlen(name);
    tod_char_anim_spec tmp = {
        .is_samurai = samurai,
        .directions = 8,
        .melee_attack_frame = 7,
        .ranged_attack_frame = 7,
        .spell_cast_frame = 7,
        .slots = {
            { .type = "Attack", .anim_dir = "ANIM_Attack" },
            { .type = "Death", .anim_dir = "ANIM_Death", .delay_milli = 1000 },
            { .type = "Hit", .anim_dir = "ANIM_Hit" },
            { .type = "Neutral", .anim_dir = "ANIM_Neutral", .delay_milli = samurai ? 3000u : 0u },
            { .type = "Run", .anim_dir = "ANIM_Run" },
            { .type = "Spell", .anim_dir = "ANIM_Attack" }
        },
        .slot_count = 6
    };
    if (len >= sizeof tmp.name)
        return TOD_S8_ANIM_ERR_LIMIT;
    memcpy(tmp.name, name, len + 1u);
    if (samurai)
        memcpy(tmp.slots[5].anim_dir, "ANIM_Special", sizeof "ANIM_Special");
    bool has_directory = false;
    for (uint32_t child = tod_xml_node_first_child(doc, root);
         child != TOD_XML_BIN_NO_INDEX; child = tod_xml_node_next_sibling(doc, child)) {
        if (!ci_eq(tod_xml_node_name(doc, child), "Animations"))
            continue;
        tod_s8_anim_status status = apply_metadata(doc, child, &tmp, &has_directory);
        if (status != TOD_S8_ANIM_OK)
            return status;
    }
    if (!has_directory) {
        tod_s8_anim_status status = normalize_path(name, tmp.directory, sizeof tmp.directory,
                                                   false, false);
        if (status != TOD_S8_ANIM_OK)
            return status;
    }
    *out_spec = tmp;
    return TOD_S8_ANIM_OK;
}

tod_s8_anim_status tod_char_anim_load_vfs(const tod_vfs *vfs, const char *xml_bin_path,
                                         tod_char_anim_spec *out_spec)
{
    if (!vfs || !xml_bin_path || !*xml_bin_path || !out_spec)
        return TOD_S8_ANIM_ERR_ARG;
    if (!tod_vfs_exists(vfs, xml_bin_path))
        return TOD_S8_ANIM_ERR_NOT_FOUND;
    tod_xml_doc *doc;
    switch (tod_xml_bin_load_vfs(vfs, xml_bin_path, &doc)) {
    case TOD_XML_BIN_OK:
        break;
    case TOD_XML_BIN_ERR_VFS:
    case TOD_XML_BIN_ERR_NOMEM:
        return TOD_S8_ANIM_ERR_VFS;
    case TOD_XML_BIN_ERR_LIMIT:
        return TOD_S8_ANIM_ERR_LIMIT;
    case TOD_XML_BIN_ERR_ARG:
        return TOD_S8_ANIM_ERR_ARG;
    default:
        return TOD_S8_ANIM_ERR_FORMAT;
    }
    tod_s8_anim_status status = tod_char_anim_from_xml(doc, out_spec);
    tod_xml_doc_free(doc);
    return status;
}

static tod_s8_anim_status find_s8(const tod_vfs *vfs, const char *ref, bool exact,
                                  bool skip_palettes, const char **out_path)
{
    size_t len = strlen(ref);
    size_t count = tod_vfs_count(vfs);
    for (size_t i = 0; i < count; ++i) {
        tod_vfs_stat entry;
        if (!tod_vfs_entry_at(vfs, i, &entry))
            return TOD_S8_ANIM_ERR_VFS;
        if (exact) {
            if (!ci_eq(entry.path, ref))
                continue;
        } else {
            if (!ci_starts(entry.path, ref))
                continue;
            const char *basename = entry.path + len;
            if (strchr(basename, '/') || !ci_ends(basename, ".s8") ||
                (skip_palettes && ci_starts(basename, "PAL_")))
                continue;
        }
        *out_path = entry.path;
        return TOD_S8_ANIM_OK;
    }
    return TOD_S8_ANIM_ERR_NOT_FOUND;
}

tod_s8_anim_status tod_char_anim_resolve_s8_vfs(const tod_vfs *vfs,
                                               const tod_char_anim_spec *spec,
                                               const char *action_type, uint8_t armor_tier,
                                               uint8_t weapon_slot, char *out_path, size_t out_cap)
{
    if (!vfs || !spec || !action_type || !out_path || armor_tier > 2 || weapon_slot > 3)
        return TOD_S8_ANIM_ERR_ARG;
    if (spec->slot_count > TOD_CHAR_ANIM_MAX_SLOTS)
        return TOD_S8_ANIM_ERR_FORMAT;
    const tod_char_anim_slot *slot = tod_char_anim_find_slot(spec, action_type);
    if (!slot)
        return TOD_S8_ANIM_ERR_NOT_FOUND;

    char directory[TOD_CHAR_ANIM_DIR_MAX];
    char anim_dir[TOD_CHAR_ANIM_DIR_MAX];
    if (!memchr(spec->directory, '\0', sizeof spec->directory) ||
        !memchr(slot->anim_dir, '\0', sizeof slot->anim_dir))
        return TOD_S8_ANIM_ERR_FORMAT;
    tod_s8_anim_status status = normalize_path(spec->directory, directory, sizeof directory,
                                               false, false);
    if (status != TOD_S8_ANIM_OK)
        return status;
    status = normalize_path(slot->anim_dir, anim_dir, sizeof anim_dir, false, false);
    if (status != TOD_S8_ANIM_OK)
        return status;
    if (!is_anim_dir(anim_dir))
        return TOD_S8_ANIM_ERR_FORMAT;

    enum { ARMOR_WEAPON, LIGHT_WEAPON, ARMOR_DEFAULT, LIGHT_DEFAULT,
           WEAPON, DEFAULT_WEAPON, DIRECT, CANDIDATE_COUNT };
    char equipment[CANDIDATE_COUNT][sizeof "Armor0/Weapon0/"] = {
        "Armor0/Weapon0/", "Armor0/Weapon0/", "Armor0/Weapon0/", "Armor0/Weapon0/",
        "Weapon0/", "Weapon0/", ""
    };
    equipment[ARMOR_WEAPON][5] = equipment[ARMOR_DEFAULT][5] = (char)('0' + armor_tier);
    equipment[ARMOR_WEAPON][13] = equipment[LIGHT_WEAPON][13] =
        equipment[WEAPON][6] = (char)('0' + weapon_slot);
    const size_t samurai_order[] = {
        ARMOR_WEAPON, LIGHT_WEAPON, ARMOR_DEFAULT, LIGHT_DEFAULT, WEAPON, DEFAULT_WEAPON, DIRECT
    };
    const size_t npc_order[] = {
        WEAPON, DEFAULT_WEAPON, DIRECT, ARMOR_WEAPON, LIGHT_WEAPON, ARMOR_DEFAULT, LIGHT_DEFAULT
    };
    const size_t *order = spec->is_samurai ? samurai_order : npc_order;
    for (size_t candidate = 0; candidate < CANDIDATE_COUNT; ++candidate) {
        size_t i = order[candidate];
        if ((!armor_tier && (i == LIGHT_WEAPON || i == LIGHT_DEFAULT)) ||
            (!weapon_slot && (i == ARMOR_DEFAULT || i == LIGHT_DEFAULT || i == DEFAULT_WEAPON)))
            continue;
        char prefix[sizeof "Characters///" + 2u * TOD_CHAR_ANIM_DIR_MAX + sizeof equipment[0]];
        int n = snprintf(prefix, sizeof prefix, "Characters/%s/%s%s/",
                         directory, equipment[i], anim_dir);
        if (n < 0 || (size_t)n >= sizeof prefix)
            return TOD_S8_ANIM_ERR_LIMIT;
        const char *path;
        status = find_s8(vfs, prefix, false, true, &path);
        if (status == TOD_S8_ANIM_ERR_NOT_FOUND)
            continue;
        if (status != TOD_S8_ANIM_OK)
            return status;
        size_t len = strlen(path);
        if (len >= out_cap)
            return TOD_S8_ANIM_ERR_LIMIT;
        memcpy(out_path, path, len + 1u);
        return TOD_S8_ANIM_OK;
    }
    return TOD_S8_ANIM_ERR_NOT_FOUND;
}

tod_s8_anim_status tod_char_anim_resolve_palette_vfs(const tod_vfs *vfs,
                                                    const char *palette_ref,
                                                    tod_s8_palette *out_pal)
{
    if (!vfs || !palette_ref || !*palette_ref || !out_pal)
        return TOD_S8_ANIM_ERR_ARG;
    char ref[TOD_CHAR_ANIM_PATH_MAX + 1u];
    tod_s8_anim_status status = normalize_path(palette_ref, ref, TOD_CHAR_ANIM_PATH_MAX, false, true);
    if (status != TOD_S8_ANIM_OK)
        return status;
    bool exact = ci_ends(ref, ".s8");
    size_t len = strlen(ref);
    if (!exact && ref[len - 1] != '/') {
        ref[len++] = '/';
        ref[len] = '\0';
    }
    const char *path;
    status = find_s8(vfs, ref, exact, false, &path);
    if (status != TOD_S8_ANIM_OK)
        return status;
    tod_s8 *s8;
    if (tod_s8_load_vfs(vfs, path, &s8) != TOD_S8_OK)
        return TOD_S8_ANIM_ERR_S8;
    tod_s8_palette palette;
    bool found = tod_s8_palette_get(s8, 0, &palette);
    tod_s8_free(s8);
    if (!found)
        return TOD_S8_ANIM_ERR_S8;
    *out_pal = palette;
    return TOD_S8_ANIM_OK;
}
