/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "sim/spells.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "fmt/xml_bin.h"
#include "sim/game.h"

enum { SPELL_FP = 65536, SPELL_CHAIN_RADIUS = 180, SPELL_CAST_RANGE = 360 };

static const char *const classes[] = {
    "Leader", "Archer", "Brick", "Ninja", "Wizard", "Swordsman", "Berserker"
};
static const char *const elements[TOD_ELEM_COUNT] = {
    "Physical", "Fire", "Water", "Earth", "Lightning", "Dark"
};

const char *tod_element_name(tod_element elem)
{
    return (unsigned)elem < TOD_ELEM_COUNT ? elements[elem] : "Unknown";
}

int tod_spells_class_index(const char *hero_id)
{
    if (hero_id)
        for (size_t i = 0; i < sizeof classes / sizeof classes[0]; ++i)
            if (strcmp(hero_id, classes[i]) == 0)
                return (int)i;
    return -1;
}

void tod_spells_init_defaults(tod_spell_catalog *cat)
{
    /* Keep base costs, attacks and class limits from the spell definitions.
       Radii, status durations and knockback use simulation units. */
    static const tod_spell_catalog defaults = {{
        {TOD_SPELL_FIRE_BALL, TOD_ELEM_FIRE, TOD_SPELL_KIND_PROJ,
         "FireBall", "Immolate", "",
         "Spells/Ball/FireBallWithTail/ANIM_FireBall/", "Spells/Ball/FireBallWithTail/ANIM_FireBall/",
         15, 2, 5, 10, 5, 5, 48, 60, 16, {0, 0, 0, 0, 10, 8, 10}, {0, 0, 0, 0, 1, 7, 26}},
        {TOD_SPELL_FIRE_BOLT, TOD_ELEM_FIRE, TOD_SPELL_KIND_PROJ,
         "FireBolt", "Fire Bolt", "",
         "Spells/Ball/FireBoltWithTail/ANIM_FireBolt/", "Spells/Ball/FireBoltWithTail/ANIM_FireBolt/",
         4, 2, 1, 5, 1, 2, 0, 30, 0, {7, 0, 6, 10, 0, 7, 5}, {1, 0, 1, 1, 0, 1, 10}},
        {TOD_SPELL_FIRE_RING, TOD_ELEM_FIRE, TOD_SPELL_KIND_AOE,
         "FireRing", "Ring of Fire", "",
         "Spells/Ring/FireRing/ANIM_FireRingMissile/", "Spells/Ring/FireRing/SND_FireRing/",
         40, 2, 10, 20, 10, 15, 100, 60, 32, {20, 0, 17, 15, 30, 20, 5}, {24, 0, 35, 22, 20, 24, 1}},
        {TOD_SPELL_FIRE_WALL, TOD_ELEM_FIRE, TOD_SPELL_KIND_AOE,
         "FireWall", "Wall of Fire", "",
         "Spells/Wall/Fire/ANIM_FireWallGrow/", "Spells/Wall/Fire/SND_FireWallStart/",
         30, 2, 5, 10, 5, 5, 85, 90, 0, {12, 7, 7, 13, 0, 12, 0}, {16, 6, 28, 12, 0, 16, 0}},
        {TOD_SPELL_WATER_BALL, TOD_ELEM_WATER, TOD_SPELL_KIND_PROJ,
         "WaterBall", "Water Ball", "",
         "Spells/Ball/WaterBallWithTail/ANIM_WaterBall/", "Spells/Ball/WaterBallWithTail/ANIM_WaterBall/",
         15, 2, 5, 10, 5, 5, 40, 150, 16, {0, 5, 0, 0, 10, 7, 10}, {0, 1, 0, 0, 1, 8, 26}},
        {TOD_SPELL_WATER_FREEZE, TOD_ELEM_WATER, TOD_SPELL_KIND_AOE,
         "WaterFreeze", "Freeze", "", "", "Spells/Freeze/SND_WaterFreeze/",
         7, 3, 0, 0, 0, 0, 64, 120, 0, {0, 0, 0, 15, 30, 0, 0}, {0, 0, 0, 22, 1, 0, 0}},
        {TOD_SPELL_WATER_SHIELD, TOD_ELEM_WATER, TOD_SPELL_KIND_BUFF,
         "WaterShield", "Water Shield", "",
         "Spells/Shield/ANIM_WaterShield/", "Spells/Shield/ANIM_WaterShield/",
         10, 2, 5, 5, 5, 5, 0, 300, 0, {5, 5, 5, 5, 6, 5, 6}, {10, 12, 1, 1, 1, 10, 3}},
        {TOD_SPELL_EARTH_BALL, TOD_ELEM_EARTH, TOD_SPELL_KIND_PROJ,
         "EarthBall", "Earth Ball", "",
         "Spells/Ball/EarthBallWithTail/ANIM_EarthBall/", "Spells/Ball/EarthBallWithTail/ANIM_EarthBall/",
         9, 4, 5, 10, 5, 5, 40, 0, 32, {0, 0, 5, 0, 10, 0, 10}, {0, 0, 1, 0, 1, 0, 26}},
        {TOD_SPELL_EARTH_WALL, TOD_ELEM_EARTH, TOD_SPELL_KIND_AOE,
         "EarthWall", "Earth Wall", "",
         "Spells/Wall/Earth/ANIM_EarthSpear1/", "Spells/Wall/Earth/SND_EarthWall/",
         30, 2, 5, 10, 5, 5, 85, 0, 0, {12, 7, 7, 13, 0, 12, 0}, {16, 6, 28, 12, 0, 16, 0}},
        {TOD_SPELL_EARTH_GUARDIAN, TOD_ELEM_EARTH, TOD_SPELL_KIND_BUFF,
         "EarthGuardian", "Earth Guardian", "",
         "Spells/Guardian/Fire/ANIM_FireGrow/", "Spells/Guardian/Fire/ANIM_FireGrow/",
         15, 5, 1, 5, 1, 2, 0, 300, 32, {0, 0, 5, 0, 25, 0, 0}, {0, 0, 1, 0, 10, 0, 0}},
        {TOD_SPELL_LIGHTNING, TOD_ELEM_LIGHTNING, TOD_SPELL_KIND_PROJ,
         "Lightning", "Lightning", "",
         "Spells/Lightning/ANIM_LightningSegment1/", "Spells/Lightning/SND_Lightning1/",
         10, 2, 1, 10, 1, 5, 0, 30, 0, {7, 5, 6, 10, 10, 10, 6}, {1, 1, 3, 1, 1, 1, 3}},
        {TOD_SPELL_LIGHTNING_CHAIN, TOD_ELEM_LIGHTNING, TOD_SPELL_KIND_CHAIN,
         "LightningChain", "Chain Lightning", "",
         "Spells/Lightning/ANIM_LightningSegment1/", "Spells/Lightning/SND_Lightning1/",
         15, 3, 1, 10, 1, 5, 0, 45, 0, {20, 0, 0, 5, 30, 0, 17}, {24, 0, 0, 1, 20, 0, 26}},
        {TOD_SPELL_HEAL, TOD_ELEM_WATER, TOD_SPELL_KIND_HEAL,
         "Heal", "Heal", "", "Spells/Cast/ANIM_CastWater/", "Spells/Cast/ANIM_CastWater/",
         5, 1, 10, 10, 10, 10, 0, 0, 0, {10, 0, 0, 0, 10, 0, 0}, {1, 0, 0, 0, 1, 0, 0}},
        {TOD_SPELL_KI_SHIELD, TOD_ELEM_PHYSICAL, TOD_SPELL_KIND_BUFF,
         "KiShield", "Ki Shield", "", "Spells/KiShield/ANIM_KiShield/", "Spells/KiShield/ANIM_KiShield/",
         20, 0, 10, 10, 5, 5, 0, 900, 0, {6, 0, 0, 5, 7, 0, 4}, {1, 0, 0, 6, 5, 0, 5}},
        {TOD_SPELL_REFLECTION, TOD_ELEM_PHYSICAL, TOD_SPELL_KIND_BUFF,
         "Reflection", "Reflection", "",
         "Spells/Reflection/ANIM_Reflection/", "Spells/Reflection/ANIM_Reflection/",
         20, 5, 0, 0, 0, 0, 0, 450, 0, {6, 0, 5, 0, 0, 5, 6}, {3, 0, 13, 0, 0, 1, 1}},
        {TOD_SPELL_TERROR, TOD_ELEM_DARK, TOD_SPELL_KIND_DEBUFF,
         "Terror", "Terror", "", "Spells/Curse/Fire/ANIM_CurseFire/", "Spells/Curse/Fire/ANIM_CurseFire/",
         10, 5, 0, 0, 0, 0, 64, 90, 0, {0, 0, 7, 0, 0, 0, 10}, {0, 0, 28, 0, 0, 0, 1}},
        {TOD_SPELL_FIRE_SPIRAL, TOD_ELEM_FIRE, TOD_SPELL_KIND_AOE,
         "FireSpiral", "Fire Spiral", "", "", "", 20, 2, 8, 12, 3, 5, 100, 60, 0, {10, 0, 0, 0, 20, 0, 10}, {1, 0, 0, 0, 1, 0, 1}},
        {TOD_SPELL_WATER_WAVE, TOD_ELEM_WATER, TOD_SPELL_KIND_AOE,
         "WaterWave", "Water Wave", "", "", "", 20, 2, 8, 12, 3, 5, 100, 45, 32, {0, 10, 0, 0, 20, 0, 0}, {0, 1, 0, 0, 1, 0, 0}},
        {TOD_SPELL_EARTH_SPEAR, TOD_ELEM_EARTH, TOD_SPELL_KIND_PROJ,
         "EarthSpear", "Earth Spear", "", "", "", 15, 2, 8, 12, 3, 5, 0, 0, 32, {0, 0, 10, 0, 20, 0, 0}, {0, 0, 1, 0, 1, 0, 0}},
        {TOD_SPELL_LIGHTNING_WAVE, TOD_ELEM_LIGHTNING, TOD_SPELL_KIND_AOE,
         "LightningWave", "Lightning Wave", "", "", "", 20, 2, 8, 12, 3, 5, 100, 60, 0, {10, 0, 0, 10, 20, 0, 0}, {1, 0, 0, 1, 1, 0, 0}},
        {TOD_SPELL_LEECH_HEALTH, TOD_ELEM_DARK, TOD_SPELL_KIND_PROJ,
         "LeechHealth", "Leech Health", "", "", "", 15, 2, 8, 12, 3, 5, 0, 0, 0, {10, 0, 0, 0, 20, 0, 10}, {1, 0, 0, 0, 1, 0, 1}},
        {TOD_SPELL_LEECH_KI, TOD_ELEM_DARK, TOD_SPELL_KIND_PROJ,
         "LeechKi", "Leech Ki", "", "", "", 15, 2, 8, 12, 3, 5, 0, 0, 0, {10, 0, 0, 0, 20, 0, 10}, {1, 0, 0, 0, 1, 0, 1}},
        {TOD_SPELL_DOUBLE_SPEED, TOD_ELEM_LIGHTNING, TOD_SPELL_KIND_BUFF,
         "DoubleSpeedMelee", "Double Speed", "", "", "", 20, 2, 0, 0, 0, 0, 0, 300, 0, {10, 0, 0, 10, 20, 0, 0}, {1, 0, 0, 1, 1, 0, 0}},
        {TOD_SPELL_BOOST_ARMOR, TOD_ELEM_EARTH, TOD_SPELL_KIND_BUFF,
         "BoostArmor", "Boost Armor", "", "", "", 20, 2, 5, 5, 2, 2, 0, 300, 0, {10, 0, 10, 0, 20, 0, 0}, {1, 0, 1, 0, 1, 0, 0}}
    }};
    *cat = defaults;
}

static uint32_t find_effect_node(const tod_xml_doc *doc, uint32_t root, const char *name)
{
    uint32_t node = tod_xml_node_find_child(doc, root, name);
    if (node != TOD_XML_BIN_NO_INDEX)
        return node;
    for (uint32_t child = tod_xml_node_first_child(doc, root); child != TOD_XML_BIN_NO_INDEX;
         child = tod_xml_node_next_sibling(doc, child)) {
        node = tod_xml_node_find_child(doc, child, name);
        if (node != TOD_XML_BIN_NO_INDEX)
            return node;
    }
    return TOD_XML_BIN_NO_INDEX;
}

static void load_text(const tod_xml_doc *doc, uint32_t node, char *out, size_t cap, bool path)
{
    const char *value = tod_xml_node_text(doc, node);
    if (!value)
        return;
    size_t i = 0;
    for (; value[i] && i + 1 < cap; ++i)
        out[i] = path && value[i] == '\\' ? '/' : value[i];
    out[i] = '\0';
}

static void load_nonnegative(const tod_xml_doc *doc, uint32_t parent, const char *name,
                             int32_t *out)
{
    int32_t value;
    if (tod_xml_node_text_i32(doc, tod_xml_node_find_child(doc, parent, name), &value) &&
        value >= 0)
        *out = value;
}

static void load_attack(const tod_xml_doc *doc, uint32_t node, tod_element elem,
                        int32_t *min, int32_t *max)
{
    const char *element = elem == TOD_ELEM_DARK ? "Poison" : tod_element_name(elem);
    char key[24];
    snprintf(key, sizeof key, "%sMin", element);
    load_nonnegative(doc, node, key, min);
    snprintf(key, sizeof key, "%sMax", element);
    load_nonnegative(doc, node, key, max);
}

static void load_spell(tod_spell_def *d, const tod_xml_doc *doc)
{
    uint32_t root = tod_xml_doc_root(doc);
    if (strcmp(tod_xml_node_name(doc, root), "Spell") != 0)
        return;
    load_text(doc, tod_xml_node_find_child(doc, root, "DisplayName"),
              d->display_name, sizeof d->display_name, false);
    load_text(doc, tod_xml_node_find_child(doc, root, "Desc"), d->desc, sizeof d->desc, false);
    uint32_t graphics = tod_xml_node_find_child(doc, root, "Graphics");
    load_text(doc, find_effect_node(doc, graphics, "File"), d->gfx_dir, sizeof d->gfx_dir, true);
    uint32_t sounds = tod_xml_node_find_child(doc, root, "Sounds");
    load_text(doc, tod_xml_node_find_child(doc, sounds, "Sound"),
              d->sound_dir, sizeof d->sound_dir, true);

    uint32_t mana = tod_xml_node_find_child(doc, root, "ManaCost");
    load_nonnegative(doc, mana, "Base", &d->mana_base);
    load_nonnegative(doc, mana, "Incr", &d->mana_incr);
    load_attack(doc, find_effect_node(doc, root, "AttackBase"), d->element,
                &d->dmg_min_base, &d->dmg_max_base);
    load_attack(doc, find_effect_node(doc, root, "AttackIncr"), d->element,
                &d->dmg_min_incr, &d->dmg_max_incr);
    if (d->kind == TOD_SPELL_KIND_HEAL) {
        uint32_t heal = tod_xml_node_find_child(doc, root, "Heal");
        load_nonnegative(doc, heal, "HitPointBase", &d->dmg_min_base);
        load_nonnegative(doc, heal, "HitPointIncr", &d->dmg_min_incr);
        d->dmg_max_base = d->dmg_min_base;
        d->dmg_max_incr = d->dmg_min_incr;
    }

    uint32_t max = tod_xml_node_find_child(doc, root, "MaxLevel");
    uint32_t req = tod_xml_node_find_child(doc, root, "LevelRequirements");
    for (size_t i = 0; i < sizeof classes / sizeof classes[0]; ++i) {
        int32_t limit = d->max_level[i], level = d->req_level[i];
        load_nonnegative(doc, max, classes[i], &limit);
        load_nonnegative(doc, req, classes[i], &level);
        if (limit <= UINT8_MAX)
            d->max_level[i] = (uint8_t)limit;
        if (level <= UINT8_MAX)
            d->req_level[i] = (uint8_t)level;
    }
}

void tod_spells_load_vfs(tod_spell_catalog *cat, const tod_vfs *vfs)
{
    if (!vfs)
        return;
    for (size_t i = 0; i < TOD_SPELL_COUNT; ++i) {
        tod_spell_def *d = &cat->defs[i];
        char path[64];
        snprintf(path, sizeof path, "Config/Spells/%s.xml.bin", d->xml_name);
        uint8_t *buf;
        size_t len;
        if (tod_vfs_read_all(vfs, path, TOD_XML_BIN_MAX_WIRE_BYTES, &buf, &len) != TOD_VFS_OK)
            continue;
        tod_xml_doc *doc;
        if (tod_xml_bin_parse(buf, len, &doc) == TOD_XML_BIN_OK) {
            load_spell(d, doc);
            tod_xml_doc_free(doc);
        }
        free(buf);
    }
}

static int32_t scaled(int32_t base, int32_t incr, uint8_t level)
{
    int64_t value = (int64_t)base + (int64_t)incr * (level > 0 ? level - 1 : 0);
    return value < 0 ? 0 : value > INT32_MAX ? INT32_MAX : (int32_t)value;
}

int32_t tod_spells_mana_cost(const tod_spell_def *d, uint8_t level)
{
    return scaled(d->mana_base, d->mana_incr, level);
}

void tod_spells_init_hero(tod_game_hero *h)
{
    static const struct {
        uint8_t count, spells[4];
        tod_element resist;
    } starts[] = {
        {2, {TOD_SPELL_HEAL, TOD_SPELL_KI_SHIELD}, TOD_ELEM_DARK},
        {2, {TOD_SPELL_WATER_BALL, TOD_SPELL_LIGHTNING}, TOD_ELEM_WATER},
        {2, {TOD_SPELL_EARTH_BALL, TOD_SPELL_EARTH_GUARDIAN}, TOD_ELEM_EARTH},
        {2, {TOD_SPELL_LIGHTNING_CHAIN, TOD_SPELL_WATER_SHIELD}, TOD_ELEM_LIGHTNING},
        {4, {TOD_SPELL_FIRE_BALL, TOD_SPELL_WATER_FREEZE, TOD_SPELL_LIGHTNING, TOD_SPELL_HEAL},
         TOD_ELEM_FIRE},
        {2, {TOD_SPELL_FIRE_BOLT, TOD_SPELL_REFLECTION}, TOD_ELEM_PHYSICAL},
        {2, {TOD_SPELL_FIRE_RING, TOD_SPELL_TERROR}, TOD_ELEM_FIRE}
    };
    memset(h->spell_lvl, 0, sizeof h->spell_lvl);
    h->status = (tod_status_effects){0};
    h->spell_points = 1;
    h->spell_cd = 0;
    h->selected_spell = TOD_SPELL_COUNT;
    int cls = tod_spells_class_index(h->id);
    if (cls < 0)
        return;
    for (size_t i = 0; i < starts[cls].count; ++i)
        h->spell_lvl[starts[cls].spells[i]] = 1;
    h->selected_spell = starts[cls].spells[0];
    h->status.resist[starts[cls].resist] = 10;
}

bool tod_spells_can_upgrade(const tod_game *g, size_t hero_idx, tod_spell_id id)
{
    if (!g || hero_idx >= TOD_GAME_PARTY || (unsigned)id >= TOD_SPELL_COUNT)
        return false;
    const tod_game_hero *h = &g->party[hero_idx];
    const tod_spell_def *d = &g->spells.defs[id];
    int cls = tod_spells_class_index(h->id);
    return cls >= 0 && h->alive && h->spell_points > 0 &&
           h->spell_lvl[id] < d->max_level[cls] && h->level >= d->req_level[cls];
}

bool tod_spells_upgrade(tod_game *g, size_t hero_idx, tod_spell_id id)
{
    if (!tod_spells_can_upgrade(g, hero_idx, id))
        return false;
    tod_game_hero *h = &g->party[hero_idx];
    ++h->spell_lvl[id];
    --h->spell_points;
    return true;
}

/* Distances are compared in pixels after bounding each axis, avoiding overflow. */
static uint64_t spell_dist(int64_t ax, int64_t ay, int64_t bx, int64_t by, uint32_t limit)
{
    int64_t dx = ax / SPELL_FP - bx / SPELL_FP;
    int64_t dy = ay / SPELL_FP - by / SPELL_FP;
    if (dx > limit || dx < -(int64_t)limit || dy > limit || dy < -(int64_t)limit)
        return UINT64_MAX;
    return (uint64_t)(dx * dx + dy * dy);
}

static size_t spell_nearest(const tod_game *g, int64_t x, int64_t y, uint32_t radius,
                            const bool *visited, int64_t origin_x, int64_t origin_y,
                            uint32_t origin_radius)
{
    size_t best = TOD_GAME_MAX_ACTORS;
    uint64_t best_dist = (uint64_t)radius * radius;
    for (size_t i = 0; i < g->actor_count && i < TOD_GAME_MAX_ACTORS; ++i) {
        const tod_game_actor *a = &g->actors[i];
        if (!a->active || !a->alive || !a->hostile || (visited && visited[i])) continue;
        if (tod_game_dist_px(origin_x, origin_y, a->x, a->y) > origin_radius ||
            !tod_game_segment_open(g, origin_x, origin_y, a->x, a->y)) continue;
        uint64_t dist = spell_dist(x, y, a->x, a->y, radius);
        if (dist <= best_dist) {
            if (best == TOD_GAME_MAX_ACTORS || dist < best_dist) { best = i; best_dist = dist; }
        }
    }
    return best;
}

void tod_spells_apply_hit(tod_game *g, size_t owner_hero, tod_game_actor *target,
                          tod_element elem, int32_t raw_dmg, uint16_t burn_ticks,
                          uint16_t freeze_ticks, uint16_t shock_ticks,
                          int32_t knockback_px, uint8_t chains_left)
{
    if (!g || owner_hero >= TOD_GAME_PARTY || !target) return;
    size_t idx = TOD_GAME_MAX_ACTORS;
    for (size_t i = 0; i < g->actor_count && i < TOD_GAME_MAX_ACTORS; ++i)
        if (target == &g->actors[i]) { idx = i; break; }
    bool visited[TOD_GAME_MAX_ACTORS] = {false};
    while (idx < TOD_GAME_MAX_ACTORS) {
        tod_game_actor *a = &g->actors[idx];
        if (!a->active || !a->alive || !a->hostile) break;
        visited[idx] = true;
        int64_t x = a->x, y = a->y;
        tod_game_damage_actor_elem(g, owner_hero, idx, raw_dmg, elem);
        if (a->alive) {
            if (burn_ticks) { a->status.burn_ticks = burn_ticks; a->status.burn_dmg = raw_dmg / 4 > 0 ? raw_dmg / 4 : 1; a->status.burn_owner = (uint8_t)owner_hero; }
            if (freeze_ticks) a->status.freeze_ticks = freeze_ticks;
            if (shock_ticks) a->status.shock_ticks = shock_ticks;
            if (elem == TOD_ELEM_DARK) { a->status.poison_ticks = 60; a->status.poison_dmg = raw_dmg / 4 > 0 ? raw_dmg / 4 : 1; a->status.poison_owner = (uint8_t)owner_hero; }
            if (knockback_px > 0) tod_game_knockback_actor(g, a, g->party[owner_hero].x, g->party[owner_hero].y, knockback_px);
        }
        if (!chains_left--) break;
        idx = spell_nearest(g, x, y, SPELL_CHAIN_RADIUS, visited, x, y, SPELL_CHAIN_RADIUS);
    }
}

bool tod_spells_cast(tod_game *g, size_t hero_idx, tod_spell_id id, int32_t target_x, int32_t target_y)
{
    if (!g || hero_idx >= TOD_GAME_PARTY || (unsigned)id >= TOD_SPELL_COUNT) return false;
    tod_game_hero *h = &g->party[hero_idx];
    uint8_t lvl = h->spell_lvl[id];
    const tod_spell_def *d = &g->spells.defs[id];
    if (!h->alive || h->spell_cd || !lvl) return false;
    int32_t cost = tod_spells_mana_cost(d, lvl);
    if (h->ki < cost) return false;
    int64_t tx = (int64_t)target_x * SPELL_FP, ty = (int64_t)target_y * SPELL_FP;
    size_t chain_target = TOD_GAME_MAX_ACTORS;
    if (d->kind == TOD_SPELL_KIND_AOE && id != TOD_SPELL_FIRE_RING) {
        if (tod_game_dist_px(h->x, h->y, tx, ty) > SPELL_CAST_RANGE ||
            !tod_game_segment_open(g, h->x, h->y, tx, ty)) return false;
    }
    if (d->kind == TOD_SPELL_KIND_CHAIN) {
        chain_target = spell_nearest(g, tx, ty, SPELL_CHAIN_RADIUS, NULL, h->x, h->y, SPELL_CAST_RANGE);
        if (chain_target == TOD_GAME_MAX_ACTORS)
            chain_target = spell_nearest(g, h->x, h->y, SPELL_CAST_RANGE, NULL, h->x, h->y, SPELL_CAST_RANGE);
        if (chain_target == TOD_GAME_MAX_ACTORS) return false;
    }
    tod_game_proj *p = NULL;
    if (d->kind == TOD_SPELL_KIND_PROJ) {
        for (size_t i = 0; i < TOD_GAME_MAX_PROJ; ++i)
            if (!g->projs[i].active) { p = &g->projs[i]; break; }
        if (!p) return false;
    }
    h->ki -= cost; h->spell_cd = 18; h->anim = TOD_ANIM_ATTACK; h->anim_tick = 0;
    tod_game_spell_audio(g, h, d);
    int32_t dmg = scaled(d->dmg_min_base, d->dmg_min_incr, lvl);
    int32_t max = scaled(d->dmg_max_base, d->dmg_max_incr, lvl);
    if (max > dmg) dmg += (int32_t)tod_rng_uniform_u64(&g->rng, (uint64_t)(max - dmg) + 1);
    if (p) {
        int64_t dx = (int64_t)target_x - h->x / SPELL_FP, dy = (int64_t)target_y - h->y / SPELL_FP;
        int64_t ax = dx < 0 ? -dx : dx, ay = dy < 0 ? -dy : dy, len = ax > ay ? ax : ay;
        if (!len) { dx = 1; len = 1; }
        *p = (tod_game_proj){.active = true, .from_party = true, .x = h->x, .y = h->y,
            .vx = dx * (8 * SPELL_FP) / len, .vy = dy * (8 * SPELL_FP) / len,
            .owner_hero = (uint8_t)hero_idx, .element = (uint8_t)d->element, .spell_id = (uint8_t)id,
            .damage = dmg, .ttl = 90, .aoe_radius = (id == TOD_SPELL_FIRE_BALL || id == TOD_SPELL_EARTH_BALL) ? 64 : 0,
            .burn_ticks = d->element == TOD_ELEM_FIRE ? 60 : 0, .freeze_ticks = d->element == TOD_ELEM_WATER ? 45 : 0,
            .shock_ticks = (d->element == TOD_ELEM_LIGHTNING) ? 60u : 0u,
            .knockback_px = d->knockback_px};
    } else if (d->kind == TOD_SPELL_KIND_AOE || d->kind == TOD_SPELL_KIND_DEBUFF) {
        int64_t x = (id == TOD_SPELL_FIRE_RING || d->kind == TOD_SPELL_KIND_DEBUFF) ? h->x : tx;
        int64_t y = (id == TOD_SPELL_FIRE_RING || d->kind == TOD_SPELL_KIND_DEBUFF) ? h->y : ty;
        for (size_t i = 0; i < g->actor_count && i < TOD_GAME_MAX_ACTORS; ++i) {
            tod_game_actor *a = &g->actors[i];
            if (!a->active || !a->alive || !a->hostile || spell_dist(x, y, a->x, a->y, d->radius_px) > (uint64_t)d->radius_px * d->radius_px) continue;
            if (!tod_game_segment_open(g, x, y, a->x, a->y)) continue;
            if (d->kind == TOD_SPELL_KIND_DEBUFF) a->status.terror_ticks = d->duration_ticks;
            else tod_spells_apply_hit(g, hero_idx, a, d->element, dmg, d->element == TOD_ELEM_FIRE ? d->duration_ticks : 0,
                                      (id == TOD_SPELL_WATER_FREEZE || id == TOD_SPELL_WATER_WAVE) ? d->duration_ticks : 0,
                                      id == TOD_SPELL_LIGHTNING_WAVE ? d->duration_ticks : 0, d->knockback_px, 0);
        }
    } else if (d->kind == TOD_SPELL_KIND_CHAIN) {
        unsigned chains = 2u + lvl;
        if (chains > 12u) chains = 12u;
        tod_spells_apply_hit(g, hero_idx, &g->actors[chain_target], d->element, dmg, 0, 0, 60, 0,
                             id == TOD_SPELL_LIGHTNING_CHAIN ? (uint8_t)chains : 0);
    } else if (d->kind == TOD_SPELL_KIND_HEAL) {
        for (size_t i = 0; i < TOD_GAME_PARTY; ++i) {
            tod_game_hero *v = &g->party[i];
            if (!v->alive) continue;
            int64_t hp = (int64_t)v->hp + dmg;
            v->hp = hp > v->max_hp ? v->max_hp : (int32_t)hp;
            v->status.burn_ticks = v->status.freeze_ticks = v->status.shock_ticks = 0;
        }
    } else if (d->kind == TOD_SPELL_KIND_BUFF) {
        if (id == TOD_SPELL_DOUBLE_SPEED) {
            h->status.haste_ticks = d->duration_ticks;
        } else if (id == TOD_SPELL_REFLECTION) {
            unsigned pct = 25u + (unsigned)lvl * 5u;
            h->status.reflect_ticks = d->duration_ticks; h->status.reflect_pct = (uint8_t)(pct > 60 ? 60 : pct);
        } else { h->status.shield_ticks = d->duration_ticks; h->status.shield_power = dmg; }
    }
    return true;
}

static void spell_tick_status(tod_status_effects *s)
{
    if (s->poison_ticks && --s->poison_ticks == 0) s->poison_dmg = 0;
    if (s->burn_ticks) --s->burn_ticks;
    if (s->freeze_ticks) --s->freeze_ticks;
    if (s->shock_ticks) --s->shock_ticks;
    if (s->terror_ticks) --s->terror_ticks;
    if (s->shield_ticks) --s->shield_ticks;
    if (s->reflect_ticks) --s->reflect_ticks;
    if (s->haste_ticks) --s->haste_ticks;
}

void tod_spells_tick_statuses(tod_game *g)
{
    if (!g) return;
    for (size_t i = 0; i < TOD_GAME_PARTY; ++i) {
        if (g->party[i].spell_cd) --g->party[i].spell_cd;
        tod_game_hero *h = &g->party[i];
        if (h->alive && h->status.poison_ticks && h->status.poison_ticks % 30 == 0)
            tod_game_damage_hero_elem(g, h, h->status.poison_dmg, TOD_ELEM_WATER);
        spell_tick_status(&h->status);
    }
    for (size_t i = 0; i < g->actor_count && i < TOD_GAME_MAX_ACTORS; ++i) {
        tod_game_actor *a = &g->actors[i];
        if (a->spell_cd) --a->spell_cd;
        if (a->active && a->alive && a->status.burn_ticks && a->status.burn_ticks % 15 == 0 && a->status.burn_owner < TOD_GAME_PARTY)
            tod_game_damage_actor_elem(g, a->status.burn_owner, i, a->status.burn_dmg, TOD_ELEM_FIRE);
        if (a->active && a->alive && a->status.poison_ticks && a->status.poison_ticks % 30 == 0 && a->status.poison_owner < TOD_GAME_PARTY)
            tod_game_damage_actor_elem(g, a->status.poison_owner, i, a->status.poison_dmg, TOD_ELEM_WATER);
        spell_tick_status(&a->status);
    }
}
