/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "sim/game.h"
#include "fmt/xml_bin.h"

#include <inttypes.h>
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { FP = 65536, ATTACK_TICKS = 18 };
#define NO_NODE TOD_XML_BIN_NO_INDEX

static int64_t clamp64(int64_t n, int64_t lo, int64_t hi)
{
    if (hi < lo || n < lo)
        return lo;
    return n > hi ? hi : n;
}

static uint64_t isqrt_u64(uint64_t n)
{
    uint64_t root = 0;
    for (uint64_t bit = UINT64_C(1) << 62; bit; bit >>= 2) {
        if (n >= root + bit) {
            n -= root + bit;
            root = (root >> 1) + bit;
        } else {
            root >>= 1;
        }
    }
    return root;
}

static int32_t px(int64_t n)
{
    /* Floor, including for negative world coordinates. */
    return (int32_t)clamp64(n / FP - (n % FP < 0), INT32_MIN, INT32_MAX);
}

static uint64_t squared_distance(int64_t dx, int64_t dy)
{
    uint64_t x = (uint64_t)(dx < 0 ? -dx : dx);
    uint64_t y = (uint64_t)(dy < 0 ? -dy : dy);
    uint64_t xx = x * x, yy = y * y;
    return yy > UINT64_MAX - xx ? UINT64_MAX : xx + yy;
}

static uint32_t dist_px(int64_t x1, int64_t y1, int64_t x2, int64_t y2)
{
    return (uint32_t)isqrt_u64(squared_distance((int64_t)px(x1) - px(x2),
                                               (int64_t)px(y1) - px(y2)));
}

/* dist_px floors each coordinate before taking the integer square root. */
static bool within_box_px(int64_t x1, int64_t y1, int64_t x2, int64_t y2,
                          uint32_t range)
{
    int64_t limit = range;
    int64_t dx = (int64_t)px(x1) - px(x2);
    if (dx > limit || dx < -limit)
        return false;
    int64_t dy = (int64_t)px(y1) - px(y2);
    return dy <= limit && dy >= -limit;
}

uint32_t tod_game_dist_px(int64_t x1, int64_t y1, int64_t x2, int64_t y2)
{
    return dist_px(x1, y1, x2, y2);
}

static unsigned char lower_ascii(unsigned char c)
{
    return c >= 'A' && c <= 'Z' ? (unsigned char)(c + 'a' - 'A') : c;
}

static bool ci_starts(const char *s, const char *prefix)
{
    if (!s)
        return false;
    while (*prefix)
        if (lower_ascii((unsigned char)*s++) != lower_ascii((unsigned char)*prefix++))
            return false;
    return true;
}

static bool ci_contains(const char *hay, const char *needle)
{
    for (; hay && *hay; ++hay)
        if (ci_starts(hay, needle))
            return true;
    return false;
}

static bool ci_eq(const char *s, const char *t)
{
    return t && ci_starts(s, t) && s[strlen(t)] == '\0';
}

static void copy_text(char *dst, size_t cap, const char *src)
{
    if (src && *src && cap) {
        size_t len = strlen(src);
        if (len >= cap)
            len = cap - 1;
        memmove(dst, src, len);
        dst[len] = '\0';
    }
}

void tod_game_clear_audio_events(tod_game *g)
{
    if (g)
        g->audio_event_count = 0;
}

static void push_audio_event(tod_game *g, tod_game_audio_kind kind, const char *actor_id,
                             uint8_t armor_tier, uint8_t weapon_slot, int32_t x, int32_t y)
{
    if (g->audio_event_count >= TOD_GAME_AUDIO_MAX)
        return;
    tod_game_audio_ev *ev = &g->audio_events[g->audio_event_count++];
    *ev = (tod_game_audio_ev){
        .kind = kind, .armor_tier = armor_tier, .weapon_slot = weapon_slot,
        .world_x = x, .world_y = y
    };
    copy_text(ev->actor_id, sizeof ev->actor_id, actor_id);
}

void tod_game_spell_audio(tod_game *g, const tod_game_hero *h, const tod_spell_def *d)
{
    size_t n = g->audio_event_count;
    push_audio_event(g, TOD_AUD_EV_SPELL, h->id, h->armor_tier, h->weapon_slot, px(h->x), px(h->y));
    if (g->audio_event_count != n) {
        g->audio_events[n].spell_id = (uint8_t)d->id;
        g->audio_events[n].element = (uint8_t)d->element;
    }
}

static void push_hero_audio(tod_game *g, tod_game_audio_kind kind, const tod_game_hero *h)
{
    push_audio_event(g, kind, h->id, h->armor_tier, h->weapon_slot, px(h->x), px(h->y));
}

static void push_actor_audio(tod_game *g, tod_game_audio_kind kind, const tod_game_actor *a)
{
    push_audio_event(g, kind, a->id, 0, 0, px(a->x), px(a->y));
}

static int32_t add_stat(int32_t value, int64_t delta)
{
    return (int32_t)clamp64(value + delta, 0, INT32_MAX);
}

static void item_set_codex_defaults(tod_game_item *it)
{
    it->codex_id = UINT8_MAX;
}

void tod_game_item_to_record(const tod_game_item *in, tod_endgame_item_record *out)
{
    *out = (tod_endgame_item_record){.codex_id = UINT8_MAX};
    if (!in->occupied)
        return;
    out->occupied = true;
    out->kind = (uint8_t)in->kind;
    out->rarity = in->rarity;
    out->bonus_dmg = in->bonus_dmg;
    out->bonus_arm = in->bonus_arm;
    out->potency = in->potency;
    out->value = in->value;
    out->waystone_depth = in->waystone_depth;
    out->codex_id = in->codex_id;
    memcpy(out->name, in->name, sizeof out->name);
    memcpy(out->affix_tag, in->affix_tag, sizeof out->affix_tag);
    out->name[sizeof out->name - 1] = '\0';
    out->affix_tag[sizeof out->affix_tag - 1] = '\0';
}

void tod_game_item_from_record(const tod_endgame_item_record *in, tod_game_item *out)
{
    *out = (tod_game_item){.equipped_by = -1};
    item_set_codex_defaults(out);
    if (!in->occupied)
        return;
    out->occupied = true;
    out->kind = (tod_loot_kind)in->kind;
    if (out->kind >= TOD_LOOT_SWORD && out->kind <= TOD_LOOT_ARMOR)
        out->durability = out->max_durability = 100;
    out->rarity = in->rarity;
    out->bonus_dmg = in->bonus_dmg;
    out->bonus_arm = in->bonus_arm;
    out->potency = in->potency;
    out->value = in->value;
    out->waystone_depth = in->waystone_depth;
    out->codex_id = in->codex_id;
    memcpy(out->name, in->name, sizeof out->name);
    memcpy(out->affix_tag, in->affix_tag, sizeof out->affix_tag);
    out->name[sizeof out->name - 1] = '\0';
    out->affix_tag[sizeof out->affix_tag - 1] = '\0';
}

static const char *field(const tod_xml_doc *doc, uint32_t node, const char *name)
{
    const char *s = tod_xml_node_text(doc, tod_xml_node_find_child(doc, node, name));
    return s && *s ? s : tod_xml_node_attr(doc, node, name);
}

static int32_t number(const tod_xml_doc *doc, uint32_t node, const char *name,
                      int32_t fallback, int32_t min, int32_t max)
{
    int32_t value;
    return tod_xml_parse_i32(field(doc, node, name), &value)
               ? (int32_t)clamp64(value, min, max) : fallback;
}

static tod_xml_doc *load_xml(const tod_game *g, const char *path)
{
    tod_xml_doc *doc = NULL;
    if (g->has_vfs)
        (void)tod_xml_bin_load_vfs(g->vfs, path, &doc);
    return doc;
}

static tod_xml_doc *load_character(const tod_game *g, const char *id)
{
    char path[128];
    int n = snprintf(path, sizeof path, "Config/Characters/%s.xml.bin", id);
    return n > 0 && (size_t)n < sizeof path ? load_xml(g, path) : NULL;
}

typedef struct {
    int32_t vit, str, dex, speed, min, max;
    uint16_t frame;
    bool hostile;
    int32_t charisma, str_max, dex_max, vit_max, cha_max, ki_max_cap;
} char_stats;

static void read_character(const tod_xml_doc *doc, char_stats *s,
                           char *name, size_t cap)
{
    if (!doc)
        return;
    uint32_t root = tod_xml_doc_root(doc);
    uint32_t stats = tod_xml_node_find_child(doc, root, "Stats");
    uint32_t attack = tod_xml_node_find_child(doc, root, "Attack");
    uint32_t damage = tod_xml_node_find_child(doc, attack, "Damage");
    uint32_t misc = tod_xml_node_find_child(doc, root, "Misc");
    uint32_t ai = tod_xml_node_find_child(doc, root, "AI");
    uint32_t anim = tod_xml_node_find_child(doc, root, "Animations");
    s->vit = number(doc, stats, "Vitality", s->vit, 0, 100000);
    s->str = number(doc, stats, "Strength", s->str, 0, 100000);
    s->dex = number(doc, stats, "Dexterity", s->dex, 0, 100000);
    s->charisma = number(doc, stats, "Charisma", s->charisma, 0, 100000);
    s->str_max = number(doc, stats, "StrengthMax", s->str_max, 1, 1000000);
    s->dex_max = number(doc, stats, "DexterityMax", s->dex_max, 1, 1000000);
    s->vit_max = number(doc, stats, "VitalityMax", s->vit_max, 1, 1000000);
    s->cha_max = number(doc, stats, "CharismaMax", s->cha_max, 1, 1000000);
    s->ki_max_cap = number(doc, stats, "KiMax", s->ki_max_cap, 1, 1000000);
    s->speed = number(doc, stats, "RunSpeed", s->speed, 1, 64);
    s->min = number(doc, damage, "Min", s->min, 0, 1000000);
    s->max = number(doc, damage, "Max", s->max, 0, 1000000);
    s->frame = (uint16_t)number(doc, anim, "MeleeAttackFrame", s->frame, 0, UINT16_MAX);
    s->hostile = number(doc, misc, "Attackable", 1, 0, 1) != 0 &&
                 !ci_eq(field(doc, ai, "Move"), "AI_CTRL_INACTION");
    copy_text(name, cap, field(doc, misc, "DisplayName"));
}

static void update_weapon(tod_game_hero *h)
{
    bool wizard = ci_eq(h->id, "Wizard");
    h->is_ranged = h->weapon_class == TOD_WEAPON_BOW || wizard;
    h->range_px = h->weapon_class == TOD_WEAPON_BOW ? 240 :
                  wizard ? 220 : ci_eq(h->id, "Swordsman") ? 52 : 54;
    (void)tod_anim_samurai_weapon_slot(h->id, h->weapon_class, &h->weapon_slot);
}

const char *tod_equip_slot_name(uint8_t slot)
{
    static const char *const names[] = {"Weapon", "Head", "Body", "Arms", "Legs", "Amulet"};
    return slot < TOD_EQUIP_SLOT_COUNT ? names[slot] : "Unknown";
}

static uint8_t item_effective_slot(const tod_game_item *it)
{
    if (it->kind == TOD_LOOT_SWORD || it->kind == TOD_LOOT_BOW)
        return TOD_SLOT_WEAPON;
    if (it->kind == TOD_LOOT_ARMOR)
        return it->equip_slot >= TOD_SLOT_HEAD && it->equip_slot < TOD_EQUIP_SLOT_COUNT ?
               it->equip_slot : TOD_SLOT_BODY;
    return TOD_EQUIP_SLOT_COUNT;
}

void tod_game_recompute_hero_gear(tod_game *g, size_t roster_idx)
{
    if (!g || roster_idx >= TOD_GAME_ROSTER_MAX) return;
    tod_game_hero *h = roster_idx < TOD_GAME_PARTY ? &g->party[roster_idx] :
                       &g->reserves[roster_idx - TOD_GAME_PARTY];
    h->weapon_class = h->base_weapon_class;
    int64_t dmg = 0, arm = 0;
    for (size_t i = 0; i < TOD_GAME_INV_MAX; ++i) {
        const tod_game_item *it = &g->inv[i];
        if (!it->occupied || it->equipped_by != (int8_t)roster_idx) continue;
        bool broken = it->max_durability && !it->durability;
        uint8_t slot = item_effective_slot(it);
        dmg += broken ? it->bonus_dmg / 2 : it->bonus_dmg;
        arm += broken ? it->bonus_arm / 2 : it->bonus_arm;
        if (slot == TOD_SLOT_WEAPON) {
            h->weapon_class = it->kind == TOD_LOOT_BOW ? TOD_WEAPON_BOW : TOD_WEAPON_SWORD;
        }
    }
    h->weapon_min = add_stat(h->base_weapon_min, dmg);
    h->weapon_max = add_stat(h->base_weapon_max, dmg);
    h->armor_def = add_stat(h->base_armor_def, arm);
    h->gear_dmg_applied = (int32_t)clamp64(dmg, -1000000, 1000000);
    h->gear_arm_applied = (int32_t)clamp64(arm, -1000000, 1000000);
    update_weapon(h);
}

bool tod_game_spend_stat_point(tod_game *g, size_t hero_idx, tod_stat_kind stat)
{
    if (!g || hero_idx >= TOD_GAME_PARTY) return false;
    tod_game_hero *h = &g->party[hero_idx];
    if (!h->alive || !h->stat_points) return false;
    switch (stat) {
    case TOD_STAT_STR:
        if (h->str >= h->str_max) return false;
        h->base_weapon_min = add_stat(h->base_weapon_min, (h->str + 1) / 12 - h->str / 12);
        h->base_weapon_max = add_stat(h->base_weapon_max, (h->str + 1) / 10 - h->str / 10);
        ++h->str; break;
    case TOD_STAT_DEX: if (h->dex >= h->dex_max) return false; ++h->dex; break;
    case TOD_STAT_VIT:
        if (h->vit >= h->vit_max || h->max_hp > 999992) return false;
        h->base_armor_def = add_stat(h->base_armor_def, (h->vit + 1) / 8 - h->vit / 8);
        ++h->vit; h->max_hp += 8; h->hp += 8; break;
    case TOD_STAT_CHA: if (h->charisma >= h->cha_max) return false; ++h->charisma; break;
    case TOD_STAT_KI: {
        if (h->max_ki >= h->ki_max_cap) return false;
        int32_t gain = h->ki_max_cap - h->max_ki;
        if (gain > 6) gain = 6;
        h->max_ki += gain; h->ki += gain; break;
    }
    default: return false;
    }
    --h->stat_points;
    tod_game_recompute_hero_gear(g, hero_idx);
    return true;
}

static void init_party(tod_game *g, uint64_t seed, int32_t w, int32_t h)
{
    static const char *const ids[] = {"Leader", "Swordsman", "Archer", "Wizard"};
    g->coop_players = 1;
    tod_rng_seed(&g->rng, seed);
    tod_game_set_canvas_size(g, w, h);
    tod_xml_doc *defaults = load_xml(g, "Config/Characters/Defaults/DefaultPC.xml.bin");
    for (size_t i = 0; i < TOD_GAME_PARTY; ++i) {
        tod_game_hero *hero = &g->party[i];
        char_stats stats = {20, 20, 20, i == 1 ? 7 : 6, 12, 20, 6, true,
                            25, 150, 150, 150, 150, 500};
        copy_text(hero->id, sizeof hero->id, ids[i]);
        copy_text(hero->display_name, sizeof hero->display_name, ids[i]);
        read_character(defaults, &stats, NULL, 0);
        tod_xml_doc *doc = load_character(g, ids[i]);
        read_character(doc, &stats, hero->display_name, sizeof hero->display_name);
        tod_xml_doc_free(doc);
        hero->vit = stats.vit;
        hero->str = stats.str;
        hero->dex = stats.dex;
        hero->charisma = stats.charisma; hero->str_max = stats.str_max;
        hero->dex_max = stats.dex_max; hero->vit_max = stats.vit_max;
        hero->cha_max = stats.cha_max; hero->ki_max_cap = stats.ki_max_cap;
        hero->hp = hero->max_hp = (int32_t)clamp64((int64_t)stats.vit * 3 + 120, 1, 1000000);
        hero->ki = hero->max_ki = (int32_t)clamp64((int64_t)stats.dex + 80, 0, 1000000);
        hero->weapon_min = (int32_t)clamp64((int64_t)stats.min + (i == 2 ? 8 : 10) +
                                           hero->str / 12, 0, 1000000);
        hero->weapon_max = (int32_t)clamp64((int64_t)(stats.max > stats.min ? stats.max : stats.min) +
                                           (i == 2 ? 12 : 14) + hero->str / 10, 0, 1000000);
        hero->speed_px = (int32_t)clamp64(stats.speed / 2, 5, 9);
        hero->armor_def = 5;
        hero->base_weapon_min = hero->weapon_min; hero->base_weapon_max = hero->weapon_max;
        hero->base_armor_def = hero->armor_def;
        hero->alive = true;
        hero->level = 1;
        hero->next_xp = 100;
        hero->attack_hit_frame = 6;
        hero->target_actor = -1;
        hero->weapon_class = i == 2 ? TOD_WEAPON_BOW : TOD_WEAPON_SWORD;
        hero->base_weapon_class = hero->weapon_class;
        update_weapon(hero);
        tod_spells_init_hero(hero);
    }
    tod_xml_doc_free(defaults);
    tod_services_init_reserves(g);
    g->selected_actor = -1;
    g->gold = 150;
    g->health_potions = 3;
    g->ki_potions = 2;
    g->inv[0] = (tod_game_item){.occupied = true, .kind = TOD_LOOT_SWORD,
                                .durability = 100, .max_durability = 100, .name = "Steel Katana +6", .bonus_dmg = 6, .equipped_by = -1};
    g->inv[1] = (tod_game_item){.occupied = true, .kind = TOD_LOOT_ARMOR,
                                .equip_slot = TOD_SLOT_BODY, .durability = 100, .max_durability = 100, .name = "Ashigaru Lacquer +8", .bonus_arm = 8, .equipped_by = -1};
    for (size_t i = 0; i < TOD_GAME_INV_MAX; ++i)
        item_set_codex_defaults(&g->inv[i]);
}

static void add_gate(tod_game *g, const char *label, const char *level, const char *point)
{
    if (!level || !*level || g->gate_count >= TOD_GAME_MAX_GATES ||
        (g->has_ini && !tod_world_ini_find(&g->world_ini, level)))
        return;
    for (size_t i = 0; i < g->gate_count; ++i)
        if (ci_eq(g->gates[i].level_name, level) &&
            ci_eq(g->gates[i].point_name, point ? point : ""))
            return;

    tod_game_gate *gate = &g->gates[g->gate_count++];
    *gate = (tod_game_gate){0};
    copy_text(gate->label, sizeof gate->label, label && *label ? label : level);
    copy_text(gate->level_name, sizeof gate->level_name, level);
    copy_text(gate->point_name, sizeof gate->point_name, point);
}

static void init_gates(tod_game *g)
{
    tod_xml_doc *doc = load_xml(g, "Config/Warlord/PortalGates.xml.bin");
    if (doc) {
        for (uint32_t i = 0; i < tod_xml_doc_node_count(doc); ++i) {
            if (!ci_eq(tod_xml_node_name(doc, i), "PortalGate"))
                continue;
            uint32_t parent = tod_xml_node_parent(doc, i);
            const char *mori = field(doc, i, "Warlord");
            if (!mori && ci_eq(tod_xml_node_name(doc, parent), "Warlord")) {
                mori = field(doc, parent, "Name");
                if (!mori)
                    mori = tod_xml_node_text(doc, parent);
            }
            if (!mori)
                mori = field(doc, parent, "Warlord");
            if (ci_eq(mori, "WARLORD_MORI")) {
                const char *point = field(doc, i, "PointName");
                if (!point || !*point)
                    point = field(doc, i, "Point");
                if (!point || !*point)
                    point = field(doc, i, "Identifier");
                add_gate(g, field(doc, i, "Name"), field(doc, i, "Level"), point);
            }
        }
        tod_xml_doc_free(doc);
    }
    add_gate(g, "Mori Shrine", "Citadel1_Shrine", "MORISHRINE");
    add_gate(g, "Mori Citadel", "Citadel1_Outside", "MORIOUTER");
    add_gate(g, "Wilderness", "Wilderness1", "WILDERNESS1");
    add_gate(g, "Mud Cave", "CaveMud1", "1");
}

static bool open_pixel(const tod_game *g, int64_t x, int64_t y)
{
    return x >= INT32_MIN && x <= INT32_MAX && y >= INT32_MIN && y <= INT32_MAX &&
           !tod_game_world_blocked(g, (int32_t)x, (int32_t)y);
}

static bool nearby_open(const tod_game *g, int32_t *x, int32_t *y, int radius)
{
    if (open_pixel(g, *x, *y))
        return true;
    for (int r = 4; r <= radius; r += 4) {
        for (int dy = -r; dy <= r; dy += 4) {
            for (int dx = -r; dx <= r; dx += 4) {
                if (dx != -r && dx != r && dy != -r && dy != r)
                    continue;
                int64_t nx = (int64_t)*x + dx, ny = (int64_t)*y + dy;
                if (open_pixel(g, nx, ny)) {
                    *x = (int32_t)nx;
                    *y = (int32_t)ny;
                    return true;
                }
            }
        }
    }
    return false;
}

static void spawn_actor(tod_game *g, const char *id, int32_t x, int32_t y)
{
    if (!id || !*id || g->actor_count >= TOD_GAME_MAX_ACTORS ||
        !nearby_open(g, &x, &y, 16))
        return;

    tod_game_actor *a = &g->actors[g->actor_count++];
    *a = (tod_game_actor){0};
    copy_text(a->id, sizeof a->id, id);
    copy_text(a->display_name, sizeof a->display_name, id);
    bool ranged = ci_contains(id, "archer") ||
                  ci_contains(id, "priestess") || ci_contains(id, "wizard");
    char_stats stats = {20, 0, 0, 3, 5, 10, 7, !ci_eq(id, "DaimyoMori"),
                        25, 150, 150, 150, 150, 500};
    tod_xml_doc *doc = load_character(g, id);
    read_character(doc, &stats, a->display_name, sizeof a->display_name);
    tod_xml_doc_free(doc);
    a->active = a->alive = true;
    a->hostile = stats.hostile;
    a->x = a->spawn_x = (int64_t)x * FP;
    a->y = a->spawn_y = (int64_t)y * FP;
    a->hp = a->max_hp = stats.vit * 2 + 25;
    a->dmg_min = stats.min;
    a->dmg_max = stats.max > stats.min ? stats.max : stats.min;
    a->speed_px = (int32_t)clamp64((stats.speed + 2) / 3, 2, 5);
    a->range_px = ranged ? 190 : 48;
    a->attack_hit_frame = stats.frame;
    a->xp_reward = 25;
}

static uint32_t find_group(const tod_xml_doc *doc, const char *id)
{
    const char *short_id = ci_starts(id, "Group") ? id + 5 : NULL;
    for (uint32_t i = 0; i < tod_xml_doc_node_count(doc); ++i) {
        const char *name = field(doc, i, "Name");
        const char *tag = tod_xml_node_name(doc, i);
        if ((ci_eq(tag, "Group") && (ci_eq(name, id) || ci_eq(name, short_id))) ||
            ci_eq(tag, id) || ci_eq(tag, short_id))
            return i;
    }
    return NO_NODE;
}

static const char *character_ref(const tod_xml_doc *doc, uint32_t node)
{
    const char *id = tod_xml_node_text(doc, node);
    if (!id || !*id)
        id = field(doc, node, "Character");
    if (!id || !*id)
        id = field(doc, node, "Name");
    return id;
}

static void spawn_group(tod_game *g, const tod_xml_doc *doc, uint32_t group,
                        const tod_world_lex_spawn *sp)
{
    static const int8_t ring[][2] = {
        {1, 0}, {1, 1}, {0, 1}, {-1, 1}, {-1, 0}, {-1, -1}, {0, -1}, {1, -1}
    };
    uint32_t leader = tod_xml_node_find_child(doc, group, "Leader");
    spawn_actor(g, character_ref(doc, leader), sp->x, sp->y);
    int32_t min = number(doc, group, "QuantityMin", 1, 0, TOD_GAME_MAX_ACTORS);
    int32_t max = number(doc, group, "QuantityMax", min, min, TOD_GAME_MAX_ACTORS);
    size_t styles = 0;
    for (uint32_t n = tod_xml_node_find_child(doc, group, "Style");
         n != NO_NODE; n = tod_xml_node_next_child_named(doc, n, "Style"))
        styles += character_ref(doc, n) != NULL;
    if (!styles)
        return;
    size_t count = (size_t)min + tod_rng_uniform_u64(&g->rng, (uint64_t)(max - min) + 1);
    for (size_t i = 0; i < count && g->actor_count < TOD_GAME_MAX_ACTORS; ++i) {
        size_t pick = (size_t)tod_rng_uniform_u64(&g->rng, styles);
        const char *id = NULL;
        for (uint32_t n = tod_xml_node_find_child(doc, group, "Style");
             n != NO_NODE; n = tod_xml_node_next_child_named(doc, n, "Style")) {
            id = character_ref(doc, n);
            if (id && pick-- == 0)
                break;
        }
        for (size_t j = 0; j < 24; ++j) {
            size_t pos = (i + j) % 24;
            int r = 16 * (1 + (int)(pos / 8));
            int64_t x = (int64_t)sp->x + ring[pos % 8][0] * r;
            int64_t y = (int64_t)sp->y + ring[pos % 8][1] * r;
            if (open_pixel(g, x, y)) {
                spawn_actor(g, id, (int32_t)x, (int32_t)y);
                break;
            }
        }
    }
}

static void spawn_level_actors(tod_game *g)
{
    static const char *const paths[] = {
        "Config/Characters/Groups/groups.xml.bin",
        "Config/Characters/Groups/groups_quest.xml.bin",
        "Config/Characters/Groups/groups_wild.xml.bin"
    };
    tod_xml_doc *docs[sizeof paths / sizeof paths[0]];
    for (size_t j = 0; j < sizeof docs / sizeof docs[0]; ++j)
        docs[j] = load_xml(g, paths[j]);
    for (size_t i = 0; i < g->lex.spawn_count && g->actor_count < TOD_GAME_MAX_ACTORS; ++i) {
        const tod_world_lex_spawn *sp = &g->lex.spawns[i];
        if (sp->alt_state)
            continue;
        uint32_t group = NO_NODE;
        size_t j = 0;
        for (; j < sizeof docs / sizeof docs[0]; ++j)
            if (docs[j] && (group = find_group(docs[j], sp->char_or_group_id)) != NO_NODE)
                break;
        if (group != NO_NODE)
            spawn_group(g, docs[j], group, sp);
        else
            spawn_actor(g, sp->char_or_group_id, sp->x, sp->y);
    }
    for (size_t j = 0; j < sizeof docs / sizeof docs[0]; ++j)
        tod_xml_doc_free(docs[j]);
}

static const int8_t formation[TOD_GAME_PARTY][2] = {
    {0, 0}, {-28, 22}, {28, 22}, {0, 44}
};

static void clear_move(tod_game_hero *h)
{
    h->has_move_target = false;
    h->path_len = h->path_idx = 0;
    h->target_x = h->target_y = 0;
}

static void place_party(tod_game *g, int32_t x, int32_t y)
{
    (void)nearby_open(g, &x, &y, 96);
    for (size_t i = 0; i < TOD_GAME_PARTY; ++i) {
        tod_game_hero *h = &g->party[i];
        clear_move(h);
        h->target_actor = -1;
        if (!h->alive)
            continue;
        size_t slot = (i + TOD_GAME_PARTY - g->active_hero) % TOD_GAME_PARTY;
        int32_t hx = (int32_t)clamp64((int64_t)x + formation[slot][0], INT32_MIN, INT32_MAX);
        int32_t hy = (int32_t)clamp64((int64_t)y + formation[slot][1], INT32_MIN, INT32_MAX);
        if (!nearby_open(g, &hx, &hy, 96)) {
            hx = x;
            hy = y;
        }
        h->x = (int64_t)hx * FP;
        h->y = (int64_t)hy * FP;
        h->anim = TOD_ANIM_NEUTRAL;
        h->anim_tick = h->attack_cd = h->hit_stun = 0;
        h->attack_did_hit = false;
    }
}

static void update_camera(tod_game *g, bool immediate)
{
    const tod_game_hero *h = &g->party[g->active_hero];
    bool shared = g->coop_players > 1;
    int64_t x = shared ? g->coop.cam_x / FP : px(h->x) - g->coop.view.w / (2 * FP);
    int64_t y = shared ? g->coop.cam_y / FP : px(h->y) - g->coop.view.h / (2 * FP);
    int64_t dx = x - g->cam_x, dy = y - g->cam_y;
    g->cam_x += immediate || (dx >= -3 && dx <= 3) ? dx : dx / 4;
    g->cam_y += immediate || (dy >= -3 && dy <= 3) ? dy : dy / 4;
    if (shared) {
        int64_t cx = g->cam_x * FP, cy = g->cam_y * FP;
        tod_coop_camera_clamp(&g->coop, &cx, &cy);
        g->cam_x = px(cx);
        g->cam_y = px(cy);
    }
    tod_game_set_canvas_size(g, g->canvas_w, g->canvas_h);
}

static bool human_seat(const tod_game *g, size_t i)
{
    return g->coop_players > 1 ? i < g->coop_players : i == g->active_hero;
}

static size_t living_actor_owner(const tod_game *g)
{
    if (g->coop_players > 1 && g->coop.cam_owner >= 0 &&
        g->coop.cam_owner < TOD_GAME_PARTY && g->party[g->coop.cam_owner].alive)
        return (size_t)g->coop.cam_owner;
    if (g->active_hero < TOD_GAME_PARTY && g->party[g->active_hero].alive)
        return g->active_hero;
    for (size_t i = 0; i < TOD_GAME_PARTY; ++i)
        if (g->party[i].alive)
            return i;
    return g->active_hero < TOD_GAME_PARTY ? g->active_hero : 0;
}

static bool coop_position_open(const tod_game *g, size_t seat, int64_t x, int64_t y)
{
    int64_t l, t, r, b;
    tod_coop_safe_rect(&g->coop, (int)seat, &l, &t, &r, &b);
    return x >= l && x <= r && y >= t && y <= b && open_pixel(g, px(x), px(y));
}

static void tick_coop(tod_game *g, const tod_game_cmd *cmd)
{
    tod_sim_hero previous[TOD_GAME_PARTY];
    memcpy(previous, g->coop.hero, sizeof previous);
    for (size_t i = 0; i < TOD_GAME_PARTY; ++i) {
        const tod_game_hero *h = &g->party[i];
        tod_sim_hero *anchor = &g->coop.hero[i];
        anchor->x = h->x;
        anchor->y = h->y;
        anchor->flags = human_seat(g, i) && h->alive ? TOD_COOP_GUARDED : 0;
        if (g->coop_players > 1)
            anchor->hw = anchor->hh = 12 * FP;
    }
    if (g->coop.cam_owner < -1 || g->coop.cam_owner >= TOD_SIM_SEATS)
        g->coop.cam_owner = -1;
    tod_sim_input input = {0};
    input.cam_request = cmd ? cmd->cam_request : 0u;
    input.cam_accept = cmd ? cmd->cam_accept : 0u;
    tod_coop_tick(&g->coop, &input);
    if (g->coop_players <= 1)
        return;

    for (size_t i = 0; i < TOD_GAME_PARTY; ++i) {
        tod_sim_hero *anchor = &g->coop.hero[i];
        tod_game_hero *h = &g->party[i];
        if (!anchor->flags)
            continue;
        if (!open_pixel(g, px(anchor->x), px(anchor->y))) {
            if (coop_position_open(g, i, previous[i].x, previous[i].y)) {
                anchor->x = previous[i].x;
                anchor->y = previous[i].y;
            } else {
                /* A join or resize can put the old position outside the view. */
                anchor->x = h->x;
                anchor->y = h->y;
                for (size_t j = 0; j < TOD_GAME_PARTY; ++j) {
                    if (g->coop.hero[j].flags &&
                        coop_position_open(g, i, g->party[j].x, g->party[j].y)) {
                        anchor->x = g->party[j].x;
                        anchor->y = g->party[j].y;
                        break;
                    }
                }
            }
        }
        h->x = anchor->x;
        h->y = anchor->y;
    }
}

static void init_coop(tod_game *g)
{
    static const int32_t synthetic_bounds[] = {64, 64, 1536, 1152};
    const int32_t *b = g->level_loaded ? g->stripped.px_bbox : synthetic_bounds;
    tod_sim_rect view;
    tod_coop_view_for_canvas(&view, g->canvas_w, g->canvas_h);
    const tod_sim_rect map = {
        (int64_t)b[0] * FP, (int64_t)b[1] * FP,
        ((int64_t)b[2] - b[0] + 1) * FP, ((int64_t)b[3] - b[1] + 1) * FP
    };
    uint32_t joined = 0;
    for (size_t i = 0; i < TOD_GAME_PARTY; ++i)
        if (human_seat(g, i) && g->party[i].alive)
            joined |= 1u << i;
    int64_t margin = g->coop_players > 1 && map.w >= view.w + 48 * FP ? 24 * FP : 0;
    tod_coop_init(&g->coop, joined, &view, &map, margin);
    if (g->coop_players > 1) {
        if (map.w <= view.w)
            g->coop.cam_x = map.x;
        if (map.h <= view.h)
            g->coop.cam_y = map.y;
    }
    tick_coop(g, NULL);
    update_camera(g, true);
}

void tod_game_set_coop_players(tod_game *g, uint8_t players)
{
    if (!g)
        return;
    uint8_t count = (uint8_t)clamp64(players, 1, TOD_GAME_PARTY);
    if (count == g->coop_players)
        return;
    if (count > 1)
        g->active_hero = 0;
    for (size_t i = 0; i < TOD_GAME_PARTY; ++i) {
        if (count > 1 || i != g->active_hero) {
            clear_move(&g->party[i]);
            g->party[i].target_actor = -1;
        }
    }
    g->coop_players = count;
    init_coop(g);
}

void tod_game_shutdown(tod_game *g)
{
    if (!g)
        return;
    tod_world_walk_free(&g->walk);
    tod_world_stripped_free(&g->stripped);
    tod_world_lex_free(&g->lex);
    tod_world_ini_free(&g->world_ini);
    free(g->visited);
    *g = (tod_game){0};
}

static tod_game_level_state *find_visited_level(tod_game *g, const char *level_name)
{
    for (size_t i = 0; i < g->visited_count; ++i) {
        tod_game_level_state *v = &g->visited[i];
        if (v->used && ci_eq(v->level_name, level_name))
            return v;
    }
    return NULL;
}

static void save_visited_level(tod_game *g)
{
    if ((g->has_vfs && !g->level_loaded) || !g->level_name[0])
        return;
    tod_game_level_state *v = find_visited_level(g, g->level_name);
    if (!v) {
        if (g->visited_count >= TOD_GAME_MAX_VISITED)
            return;
        if (!g->visited) {
            g->visited = calloc(TOD_GAME_MAX_VISITED, sizeof *g->visited);
            if (!g->visited)
                return;
        }
        v = &g->visited[g->visited_count++];
    }
    v->used = true;
    copy_text(v->level_name, sizeof v->level_name, g->level_name);
    memcpy(v->emlt_opened, g->emlt_opened, sizeof v->emlt_opened);
    v->actor_count = g->actor_count;
    memcpy(v->actors, g->actors, sizeof v->actors);
    memcpy(v->loot, g->loot, sizeof v->loot);
    v->has_endgame_features = g->endgame_enabled && !g->in_procedural_dungeon;
    if (v->has_endgame_features) {
        v->entrance_count = g->entrance_count;
        memcpy(v->entrances, g->entrances, sizeof v->entrances);
        v->prop_count = g->prop_count;
        memcpy(v->props, g->props, sizeof v->props);
    } else {
        v->entrance_count = v->prop_count = 0;
        memset(v->entrances, 0, sizeof v->entrances);
        memset(v->props, 0, sizeof v->props);
    }
}

static int32_t offset_px(int32_t value, int32_t delta)
{
    return (int32_t)clamp64((int64_t)value + delta, INT32_MIN, INT32_MAX);
}

static void push_popup(tod_game *g, int32_t x, int32_t y, int32_t value,
                       bool is_crit, bool is_heal)
{
    size_t slot = 0;
    for (size_t i = 0; i < TOD_ENDGAME_DMG_POPUPS; ++i) {
        if (!g->popups[i].active) {
            slot = i;
            break;
        }
        if (g->popups[i].ttl < g->popups[slot].ttl)
            slot = i;
    }
    g->popups[slot] = (tod_endgame_dmg_popup){
        .active = true, .x = x, .y = y, .value = value, .ttl = 24,
        .is_crit = is_crit, .is_heal = is_heal
    };
}

static void spawn_endgame_prop(tod_game *g, tod_endgame_prop_kind kind,
                               int32_t x, int32_t y, const char *label)
{
    if (g->prop_count >= TOD_ENDGAME_PROPS_MAX || !nearby_open(g, &x, &y, 128))
        return;
    tod_endgame_prop *prop = &g->props[g->prop_count++];
    *prop = (tod_endgame_prop){.active = true, .kind = kind, .x = x, .y = y};
    copy_text(prop->label, sizeof prop->label, label);
}

static void add_entrance(tod_game *g, tod_entrance_kind kind, int32_t x, int32_t y,
                         const char *label, const char *dest_level, const char *dest_point,
                         uint32_t depth, uint64_t seed)
{
    if (g->entrance_count >= TOD_ENDGAME_ENTRANCES_MAX || !nearby_open(g, &x, &y, 128))
        return;
    tod_endgame_entrance *e = &g->entrances[g->entrance_count++];
    *e = (tod_endgame_entrance){
        .active = true, .kind = kind, .x = x, .y = y, .target_depth = depth, .seed = seed
    };
    copy_text(e->label, sizeof e->label, label);
    copy_text(e->dest_level, sizeof e->dest_level, dest_level);
    copy_text(e->dest_point, sizeof e->dest_point, dest_point);
}

static void add_floor_entrance(tod_game *g, tod_entrance_kind kind, int32_t x,
                               int32_t y, const char *label, uint32_t depth)
{
    char level[64];
    tod_endgame_pick_floor_level(&g->world_ini, &g->endgame_rng, kind, depth, level);
    uint64_t seed = tod_rng_next_u64(&g->endgame_rng);
    add_entrance(g, kind, x, y, label, level, NULL, depth, seed);
}

static void scale_hostile(tod_game *g, tod_game_actor *a, uint32_t depth)
{
    a->max_hp = tod_endgame_scale_stat(a->max_hp, depth, g->difficulty, true);
    if (a->alive)
        a->hp = tod_endgame_scale_stat(a->hp, depth, g->difficulty, true);
    a->dmg_min = tod_endgame_scale_stat(a->dmg_min, depth, g->difficulty, false);
    a->dmg_max = tod_endgame_scale_stat(a->dmg_max, depth, g->difficulty, false);
}

static void roll_elite(tod_game *g, tod_game_actor *a, bool boss)
{
    a->elite_tier = boss ? 2 : 1;
    a->affix_mask = tod_endgame_roll_affixes(&g->endgame_rng, g->dungeon_depth, boss,
                                            a->affix_label, sizeof a->affix_label);
    if (a->affix_mask & TOD_AFFIX_FAST) a->speed_px = add_stat(a->speed_px, 2);
    int hp_pct = boss ? 150 : 50, dmg_pct = boss ? 40 : 20;
    a->max_hp = add_stat(a->max_hp, (int64_t)a->max_hp * hp_pct / 100);
    a->hp = add_stat(a->hp, (int64_t)a->hp * hp_pct / 100);
    a->dmg_min = add_stat(a->dmg_min, (int64_t)a->dmg_min * dmg_pct / 100);
    a->dmg_max = add_stat(a->dmg_max, (int64_t)a->dmg_max * dmg_pct / 100);
    a->xp_reward += boss ? 200u : 75u;
    if (boss)
        copy_text(a->display_name, sizeof a->display_name, "Boss Guardian");
}

static void add_uber_entrance(tod_game *g, int32_t ax, int32_t ay)
{
    add_floor_entrance(g, TOD_ENTRANCE_UBER, offset_px(ax, 96), offset_px(ay, 12),
                       "Uber Lair Portal", g->dungeon_depth ? g->dungeon_depth : 1);
}

static bool restore_visited_level(tod_game *g, const char *level_name,
                                  bool *out_restored_features)
{
    if (out_restored_features)
        *out_restored_features = false;
    const tod_game_level_state *v = find_visited_level(g, level_name);
    if (!v)
        return false;
    g->actor_count = v->actor_count;
    memcpy(g->actors, v->actors, sizeof g->actors);
    memcpy(g->loot, v->loot, sizeof g->loot);
    memcpy(g->emlt_opened, v->emlt_opened, sizeof g->emlt_opened);
    if (!g->endgame_enabled || !v->has_endgame_features)
        return true;

    g->entrance_count = v->entrance_count;
    memcpy(g->entrances, v->entrances, sizeof g->entrances);
    g->prop_count = v->prop_count;
    memcpy(g->props, v->props, sizeof g->props);
    if (out_restored_features)
        *out_restored_features = true;

    if (!g->uber_portal_open) {
        size_t kept = 0;
        for (size_t i = 0; i < g->entrance_count; ++i)
            if (g->entrances[i].kind != TOD_ENTRANCE_UBER)
                g->entrances[kept++] = g->entrances[i];
        g->entrance_count = kept;
        memset(g->entrances + kept, 0,
               sizeof g->entrances - kept * sizeof g->entrances[0]);
    } else {
        for (size_t i = 0; i < g->entrance_count; ++i)
            if (g->entrances[i].active && g->entrances[i].kind == TOD_ENTRANCE_UBER)
                return true;
        const tod_game_hero *hero = &g->party[living_actor_owner(g)];
        add_uber_entrance(g, px(hero->x), px(hero->y));
    }
    return true;
}

static void populate_endgame_features(tod_game *g, const tod_game_actor *boss)
{
    memset(g->entrances, 0, sizeof g->entrances);
    memset(g->props, 0, sizeof g->props);
    g->entrance_count = g->prop_count = 0;
    if (!g->endgame_enabled)
        return;

    const tod_game_hero *hero = &g->party[living_actor_owner(g)];
    int32_t ax = px(hero->x), ay = px(hero->y);
    if (g->in_procedural_dungeon) {
        add_entrance(g, TOD_ENTRANCE_RETURN, offset_px(ax, -44), offset_px(ay, -26),
                     "Return Portal", g->return_level, g->return_point, 0, 0);
        uint32_t depth = g->dungeon_depth == UINT32_MAX ? UINT32_MAX : g->dungeon_depth + 1;
        int32_t sx = boss ? px(boss->x) : offset_px(ax, 120);
        int32_t sy = boss ? px(boss->y) : offset_px(ay, -76);
        add_floor_entrance(g, TOD_ENTRANCE_DEEP_STAIRS, sx, sy, "Deeper Abyssal Stairs", depth);
        for (int i = 0; i < 4; ++i) {
            int32_t cx = (int32_t)((int64_t)ax + ((int64_t)sx - ax) * (i + 1) / 5);
            int32_t cy = (int32_t)((int64_t)ay + ((int64_t)sy - ay) * (i + 1) / 5);
            spawn_endgame_prop(g, TOD_PROP_CHEST, cx, offset_px(cy, i % 2 ? 80 : -80),
                               "Treasure Chest");
        }
        spawn_endgame_prop(g, TOD_PROP_HEAL_SHRINE, offset_px(ax, 40), offset_px(ay, 62),
                           "Healing Shrine");
        spawn_endgame_prop(g, TOD_PROP_FRENZY_SHRINE, offset_px(ax, -46), offset_px(ay, 72),
                           "Frenzy Shrine");
    } else {
        uint32_t depth = g->dungeon_depth ? g->dungeon_depth : 1;
        add_floor_entrance(g, TOD_ENTRANCE_CAVE, offset_px(ax, 76), offset_px(ay, -34),
                           "Cave Rift", depth);
        add_floor_entrance(g, TOD_ENTRANCE_SHRINE, offset_px(ax, -82), offset_px(ay, -28),
                           "Shrine Crypt", depth);
        add_floor_entrance(g, TOD_ENTRANCE_PORTAL, offset_px(ax, 12), offset_px(ay, -84),
                           "Rift Portal", depth);
        if (g->uber_portal_open)
            add_uber_entrance(g, ax, ay);
        spawn_endgame_prop(g, TOD_PROP_CUBE_ALTAR, offset_px(ax, 12), offset_px(ay, 42),
                           "Cube Altar");
        spawn_endgame_prop(g, TOD_PROP_HEAL_SHRINE, offset_px(ax, -66), offset_px(ay, 78),
                           "Healing Shrine");
        spawn_endgame_prop(g, TOD_PROP_CHEST, offset_px(ax, 78), offset_px(ay, 90),
                           "Relic Chest");
    }
}

static void populate_endgame_level(tod_game *g)
{
    tod_game_actor *boss = NULL;
    if (g->endgame_enabled) {
        const tod_game_hero *hero = &g->party[g->active_hero];
        uint32_t depth = g->dungeon_depth ? g->dungeon_depth : 1;
        uint32_t farthest = 0;
        for (size_t i = 0; i < g->actor_count; ++i) {
            tod_game_actor *a = &g->actors[i];
            if (!a->active || !a->hostile)
                continue;
            scale_hostile(g, a, depth);
            if (g->in_procedural_dungeon && a->alive) {
                uint32_t distance = dist_px(hero->x, hero->y, a->x, a->y);
                if (!boss || distance > farthest) {
                    boss = a;
                    farthest = distance;
                }
            }
        }
        if (g->in_procedural_dungeon) {
            if (!boss) {
                int32_t x = offset_px(px(hero->x), 120), y = offset_px(px(hero->y), -76);
                size_t slot = g->actor_count;
                if (nearby_open(g, &x, &y, 128))
                    spawn_actor(g, "Oni", x, y);
                if (g->actor_count > slot) {
                    boss = &g->actors[slot];
                    boss->hostile = true;
                    scale_hostile(g, boss, depth);
                }
            }
            for (size_t i = 0; i < g->actor_count; ++i) {
                tod_game_actor *a = &g->actors[i];
                if (a != boss && a->active && a->alive && a->hostile &&
                    tod_rng_uniform_u64(&g->endgame_rng, 100) < 35)
                    roll_elite(g, a, false);
            }
            if (boss)
                roll_elite(g, boss, true);
        }
    }
    populate_endgame_features(g, boss);
}

static int change_level(tod_game *g, const char *level_name, const char *point_name,
                        bool save_current)
{
    if (!g || !g->has_vfs || !g->has_ini || !level_name)
        return -1;
    const tod_world_level_info *level = tod_world_ini_find(&g->world_ini, level_name);
    if (!level)
        return -1;

    char path[512];
    const char *root = ci_starts(level->level_dir, "World/") ? "" : "World/";
    int stem = snprintf(path, sizeof path, "%s%s/%s", root, level->level_dir,
                        level->lex_prefix);
    if (stem < 0 || (size_t)stem + sizeof ".stripped.sp" > sizeof path)
        return -1;

    if (save_current && !g->endgame_enabled)
        save_visited_level(g);

    tod_world_lex new_lex = {0};
    tod_world_stripped new_stripped = {0};
    tod_world_walk new_walk = {0};
    strcpy(path + stem, ".lex");
    if (tod_world_lex_load_vfs(g->vfs, path, &new_lex) != TOD_WORLD_OK)
        goto fail;
    strcpy(path + stem, ".stripped.sp");
    if (tod_world_stripped_load_vfs(g->vfs, path, &new_stripped) != TOD_WORLD_OK) {
        strcpy(path + stem, ".stripped.mp");
        if (tod_world_stripped_load_vfs(g->vfs, path, &new_stripped) != TOD_WORLD_OK)
            goto fail;
    }
    strcpy(path + stem, ".walk.sp");
    bool has_walk = tod_world_walk_load_vfs(g->vfs, path, &new_walk) == TOD_WORLD_OK;
    if (!has_walk) {
        strcpy(path + stem, ".walk.mp");
        has_walk = tod_world_walk_load_vfs(g->vfs, path, &new_walk) == TOD_WORLD_OK;
    }
    if (!has_walk)
        goto fail;

    /* point_name can point into an outgoing LEX portal. */
    const char *const candidates[] = {point_name, "MORIOUTER", "MORISHRINE", "1"};
    const tod_world_point *point = NULL;
    for (size_t i = 0; i < sizeof candidates / sizeof candidates[0] && !point; ++i)
        if (candidates[i] && *candidates[i])
            point = tod_world_stripped_find(&new_stripped, candidates[i]);
    if (!point && new_stripped.point_count)
        point = &new_stripped.points[0];
    const int32_t *b = new_stripped.px_bbox;
    int32_t sx = point ? point->world_x : (int32_t)(((int64_t)b[0] + b[2]) / 2);
    int32_t sy = point ? point->world_y : (int32_t)(((int64_t)b[1] + b[3]) / 2);

    if (save_current && g->endgame_enabled)
        save_visited_level(g);
    tod_world_lex_free(&g->lex);
    tod_world_stripped_free(&g->stripped);
    tod_world_walk_free(&g->walk);
    g->lex = new_lex;
    g->stripped = new_stripped;
    g->walk = new_walk;
    g->level_loaded = true;
    g->has_walk = has_walk;
    copy_text(g->level_name, sizeof g->level_name, level->level_name);
    copy_text(g->display_name, sizeof g->display_name, level->display_name);
    place_party(g, sx, sy);
    memset(g->projs, 0, sizeof g->projs);
    memset(g->emlt_opened, 0, sizeof g->emlt_opened);
    g->selected_actor = -1;
    if (!g->gate_count)
        init_gates(g);
    init_coop(g);
    bool restored_features = false;
    bool restored = !g->in_procedural_dungeon &&
                    restore_visited_level(g, level->level_name, &restored_features);
    if (!restored) {
        memset(g->loot, 0, sizeof g->loot);
        memset(g->actors, 0, sizeof g->actors);
        g->actor_count = 0;
        spawn_level_actors(g);
    }
    ++g->transitions;
    if (g->endgame_enabled && restored) {
        if (!restored_features)
            populate_endgame_features(g, NULL);
    } else {
        populate_endgame_level(g);
    }
    char msg[96];
    (void)snprintf(msg, sizeof msg, "Entered %s", g->display_name);
    tod_game_push_msg(g, msg);
    push_hero_audio(g, TOD_AUD_EV_PORTAL, &g->party[living_actor_owner(g)]);
    return 0;

fail:
    tod_world_walk_free(&new_walk);
    tod_world_stripped_free(&new_stripped);
    tod_world_lex_free(&new_lex);
    return -1;
}

int tod_game_change_level(tod_game *g, const char *level_name, const char *point_name)
{
    if (!g)
        return -1;

    bool was_in_dungeon = g->in_procedural_dungeon;
    uint32_t old_depth = g->dungeon_depth;
    char old_return_level[sizeof g->return_level];
    char old_return_point[sizeof g->return_point];
    memcpy(old_return_level, g->return_level, sizeof old_return_level);
    memcpy(old_return_point, g->return_point, sizeof old_return_point);

    if (was_in_dungeon) {
        g->in_procedural_dungeon = false;
        g->dungeon_depth = 1;
        g->return_level[0] = g->return_point[0] = '\0';
    }

    int rc = change_level(g, level_name, point_name, !was_in_dungeon);
    if (rc == 0)
        tod_quests_on_level_enter(g, g->level_name);
    if (rc != 0 && was_in_dungeon) {
        g->in_procedural_dungeon = true;
        g->dungeon_depth = old_depth;
        memcpy(g->return_level, old_return_level, sizeof old_return_level);
        memcpy(g->return_point, old_return_point, sizeof old_return_point);
    }
    return rc;
}

static void spawn_synthetic_actors(tod_game *g)
{
    spawn_actor(g, "DaimyoMori", 340, 440);
    spawn_actor(g, "Yamainu", 740, 440);
    spawn_actor(g, "Bakeyoroi", 800, 480);
    spawn_actor(g, "SkeletonArcher", 860, 420);
    spawn_actor(g, "Oni", 920, 460);
}

static void init_ai(tod_game *g)
{
    g->ai.stance = TOD_STANCE_NEUTRAL;
    g->ai.formation = TOD_FORM_WEDGE;
    g->ai.params[TOD_STANCE_AGGRESSIVE] = (tod_tactic_params){320, 300, 25, 20};
    g->ai.params[TOD_STANCE_NEUTRAL] = (tod_tactic_params){240, 200, 35, 30};
    g->ai.params[TOD_STANCE_DEFENSIVE] = (tod_tactic_params){160, 120, 50, 40};
    g->ai.params[TOD_STANCE_HOLD] = (tod_tactic_params){0, 360, 35, 30};
}

void tod_game_init_synthetic(tod_game *g, uint64_t seed, int32_t canvas_w, int32_t canvas_h)
{
    if (!g)
        return;
    *g = (tod_game){0};
    tod_quests_init(&g->quests);
    init_ai(g);
    tod_spells_init_defaults(&g->spells);
    init_party(g, seed, canvas_w, canvas_h);
    copy_text(g->level_name, sizeof g->level_name, "SyntheticField");
    copy_text(g->display_name, sizeof g->display_name, "Synthetic Test Field");
    place_party(g, 420, 440);
    spawn_synthetic_actors(g);
    add_gate(g, "Shrine", "Citadel1_Shrine", "MORISHRINE");
    add_gate(g, "Field", "SyntheticField", "1");
    init_coop(g);
    tod_game_push_msg(g, "Welcome to Throne of Darkness");
    populate_endgame_level(g);
}

int tod_game_init_vfs(tod_game *g, const tod_vfs *vfs, const char *start_level,
                      uint64_t seed, int32_t canvas_w, int32_t canvas_h)
{
    if (!g || !vfs)
        return -1;
    *g = (tod_game){0};
    tod_quests_init(&g->quests);
    init_ai(g);
    tod_spells_init_defaults(&g->spells);
    tod_spells_load_vfs(&g->spells, vfs);
    g->vfs = vfs;
    g->has_vfs = true;
    if (tod_world_ini_load_vfs(vfs, "World/world.ini", &g->world_ini) == TOD_WORLD_OK) {
        g->has_ini = true;
        init_party(g, seed, canvas_w, canvas_h);
        init_gates(g);
        if (tod_game_change_level(g, start_level && *start_level ? start_level :
                                  "Citadel1_Shrine", NULL) == 0) {
            g->transitions = 0;
            tod_game_clear_audio_events(g);
            tod_game_push_msg(g, "Welcome to Throne of Darkness");
            return 0;
        }
    }
    tod_game_shutdown(g);
    return -1;
}

static int32_t roll_range(tod_game *g, int32_t lo, int32_t hi)
{
    uint64_t span = (uint64_t)(clamp64(hi, lo, INT32_MAX) - lo) + 1;
    return (int32_t)((int64_t)lo + (int64_t)tod_rng_uniform_u64(&g->rng, span));
}

static bool segment_step_open(const tod_game *g, int64_t fx, int64_t fy, int64_t tx, int64_t ty)
{
    int64_t x = px(fx), y = px(fy);
    const int64_t x1 = px(tx), y1 = px(ty);
    if (!open_pixel(g, x, y) || !open_pixel(g, x1, y1))
        return false;

    const int64_t dx = llabs(x1 - x), dy = -llabs(y1 - y);
    const int64_t sx = x < x1 ? 1 : -1;
    const int64_t sy = y < y1 ? 1 : -1;
    int64_t err = dx + dy;
    while (x != x1 || y != y1) {
        const int64_t twice_err = 2 * err;
        int64_t nx = x, ny = y;
        if (twice_err >= dy) {
            err += dy;
            nx += sx;
        }
        if (twice_err <= dx) {
            err += dx;
            ny += sy;
        }
        if (!open_pixel(g, nx, ny))
            return false;
        if (nx != x && ny != y && (!open_pixel(g, nx, y) || !open_pixel(g, x, ny)))
            return false;
        x = nx;
        y = ny;
    }
    return true;
}

bool tod_game_segment_open(const tod_game *g, int64_t x1, int64_t y1, int64_t x2, int64_t y2)
{
    return segment_step_open(g, x1, y1, x2, y2);
}

bool tod_game_step_pos(const tod_game *g, int64_t *x, int64_t *y, int64_t dx, int64_t dy)
{
    int64_t nx = clamp64(*x + dx, (int64_t)INT32_MIN * FP, (int64_t)INT32_MAX * FP);
    int64_t ny = clamp64(*y + dy, (int64_t)INT32_MIN * FP, (int64_t)INT32_MAX * FP);
    if ((nx != *x || ny != *y) && segment_step_open(g, *x, *y, nx, ny)) {
        *x = nx;
        *y = ny;
        return true;
    }
    if (nx != *x && segment_step_open(g, *x, *y, nx, *y)) {
        *x = nx;
        return true;
    }
    if (ny != *y && segment_step_open(g, *x, *y, *x, ny)) {
        *y = ny;
        return true;
    }
    if (g->level_loaded && (dx != 0 || dy != 0)) {
        int64_t adx = dx < 0 ? -dx : dx;
        int64_t ady = dy < 0 ? -dy : dy;
        int64_t mag = adx > ady ? adx : ady;
        int64_t half = mag / 2;
        static const int8_t iso_dirs[4][2] = {{1, 1}, {1, -1}, {-1, 1}, {-1, -1}};
        for (size_t k = 0; k < 4; ++k) {
            int64_t sx = iso_dirs[k][0] * mag;
            int64_t sy = iso_dirs[k][1] * half;
            if (sx * dx + sy * dy <= 0)
                continue;
            int64_t tx = clamp64(*x + sx, (int64_t)INT32_MIN * FP, (int64_t)INT32_MAX * FP);
            int64_t ty = clamp64(*y + sy, (int64_t)INT32_MIN * FP, (int64_t)INT32_MAX * FP);
            if ((tx != *x || ty != *y) && segment_step_open(g, *x, *y, tx, ty)) {
                *x = tx;
                *y = ty;
                return true;
            }
        }
    }
    return false;
}

void tod_game_knockback_actor(const tod_game *g, tod_game_actor *a, int64_t sx, int64_t sy, int32_t distance)
{
    int64_t dx = (int64_t)px(a->x) - px(sx), dy = (int64_t)px(a->y) - px(sy);
    uint64_t len = isqrt_u64(squared_distance(dx, dy));
    if (!len || distance <= 0) return;
    int64_t ox = a->x, oy = a->y;
    for (int64_t i = 1; i <= distance; ++i) {
        int64_t nx = clamp64(ox + (dx * FP / (int64_t)len) * i, (int64_t)INT32_MIN * FP, (int64_t)INT32_MAX * FP);
        int64_t ny = clamp64(oy + (dy * FP / (int64_t)len) * i, (int64_t)INT32_MIN * FP, (int64_t)INT32_MAX * FP);
        if (!segment_step_open(g, a->x, a->y, nx, ny)) break;
        a->x = nx; a->y = ny;
    }
}

static int load_endgame_level(tod_game *g, const char *level, const char *point,
                              const char *label)
{
    if (g->has_vfs)
        return change_level(g, level, point, false);

    memset(g->projs, 0, sizeof g->projs);
    memset(g->emlt_opened, 0, sizeof g->emlt_opened);
    g->selected_actor = -1;
    copy_text(g->level_name, sizeof g->level_name, level);
    copy_text(g->display_name, sizeof g->display_name, label);
    place_party(g, 420, 440);
    init_coop(g);
    bool restored_features = false;
    bool restored = !g->in_procedural_dungeon &&
                    restore_visited_level(g, g->level_name, &restored_features);
    if (!restored) {
        memset(g->actors, 0, sizeof g->actors);
        memset(g->loot, 0, sizeof g->loot);
        g->actor_count = 0;
        spawn_synthetic_actors(g);
    }
    ++g->transitions;
    if (!restored)
        populate_endgame_level(g);
    else if (!restored_features)
        populate_endgame_features(g, NULL);
    push_hero_audio(g, TOD_AUD_EV_PORTAL, &g->party[living_actor_owner(g)]);
    return 0;
}

static bool follow_endgame_entrance(tod_game *g, const tod_endgame_entrance *e)
{
    const bool was_in_dungeon = g->in_procedural_dungeon;
    const bool uber_was_open = g->uber_portal_open;
    const uint32_t old_depth = g->dungeon_depth;
    const tod_rng old_rng = g->endgame_rng;
    char old_return_level[sizeof g->return_level];
    char old_return_point[sizeof g->return_point];
    memcpy(old_return_level, g->return_level, sizeof old_return_level);
    memcpy(old_return_point, g->return_point, sizeof old_return_point);

    const bool returning = e->kind == TOD_ENTRANCE_RETURN;
    const char *level = e->dest_level[0] ? e->dest_level : g->return_level;
    const char *point = e->dest_point[0] ? e->dest_point : returning ? g->return_point : NULL;
    if (!*level)
        return false;
    if (!returning && !was_in_dungeon) {
        save_visited_level(g);
        copy_text(g->return_level, sizeof g->return_level, g->level_name);
        g->return_point[0] = '\0';
    }

    g->in_procedural_dungeon = !returning;
    g->dungeon_depth = returning || !e->target_depth ? 1u : e->target_depth;
    if (e->kind == TOD_ENTRANCE_UBER)
        g->uber_portal_open = false;
    if (!returning)
        tod_rng_seed(&g->endgame_rng, e->seed ? e->seed : (g->world_seed ^ g->dungeon_depth));
    if (load_endgame_level(g, level, point, returning ? "Synthetic Test Field" : e->label) != 0) {
        g->in_procedural_dungeon = was_in_dungeon;
        g->uber_portal_open = uber_was_open;
        g->dungeon_depth = old_depth;
        g->endgame_rng = old_rng;
        memcpy(g->return_level, old_return_level, sizeof old_return_level);
        memcpy(g->return_point, old_return_point, sizeof old_return_point);
        return false;
    }
    if (returning)
        g->return_level[0] = g->return_point[0] = '\0';
    return true;
}

static bool enter_endgame_entrance(tod_game *g, size_t idx)
{
    if (idx >= g->entrance_count || !g->entrances[idx].active)
        return false;
    tod_endgame_entrance e = g->entrances[idx];
    return follow_endgame_entrance(g, &e);
}

void tod_game_enable_endgame(tod_game *g, tod_difficulty diff, bool hardcore,
                             uint64_t world_seed, uint32_t start_depth,
                             tod_endgame_profile *profile, uint64_t clan_id)
{
    if (!g || g->endgame_enabled)
        return;
    g->endgame_enabled = true;
    g->difficulty = diff;
    g->hardcore_enabled = hardcore;
    g->hardcore_dead = hardcore && tod_endgame_profile_is_fallen(profile, clan_id);
    g->hardcore_ledger_error = false;
    g->world_seed = world_seed;
    g->dungeon_depth = start_depth ? start_depth : 1u;
    g->profile = profile;
    g->profile_id = profile ? profile->profile_id : 0;
    g->vault_seq = (profile && clan_id) ? tod_endgame_profile_clan_vault_seq(profile, clan_id) : 0;
    g->profile_needs_commit = false;
    g->clan_id = clan_id;
    g->clan_nonce = (profile && clan_id) ? tod_endgame_profile_clan_nonce(profile, clan_id) : 0;
    tod_rng_seed(&g->endgame_rng, world_seed);
    populate_endgame_level(g);
}

void tod_game_reset_world(tod_game *g)
{
    if (!g || !g->endgame_enabled || g->hardcore_dead)
        return;
    char level[sizeof g->level_name] = {0};
    copy_text(level, sizeof level, g->in_procedural_dungeon ? g->return_level : g->level_name);
    const bool was_in_dungeon = g->in_procedural_dungeon;
    const uint32_t old_depth = g->dungeon_depth;
    const size_t old_visited_count = g->visited_count;
    g->visited_count = 0;
    g->in_procedural_dungeon = false;
    g->dungeon_depth = 1;
    if (load_endgame_level(g, level, NULL, "Synthetic Test Field") != 0) {
        g->visited_count = old_visited_count;
        g->in_procedural_dungeon = was_in_dungeon;
        g->dungeon_depth = old_depth;
        tod_game_push_msg(g, "World reset failed");
        return;
    }
    if (g->visited)
        memset(g->visited, 0, TOD_GAME_MAX_VISITED * sizeof *g->visited);
    g->return_level[0] = g->return_point[0] = '\0';
    ++g->terror_zone_idx;
    g->terror_ticks = 0;
    tod_game_push_msg(g, "World reset - Terrorized zone shifted");
}

int tod_game_activate_waystone(tod_game *g, int inv_idx)
{
    if (!g || !g->endgame_enabled || g->hardcore_dead || inv_idx < 0 ||
        inv_idx >= TOD_GAME_INV_MAX || !g->inv[inv_idx].occupied ||
        g->inv[inv_idx].kind != TOD_LOOT_WAYSTONE)
        return -1;
    tod_game_item *item = &g->inv[inv_idx];
    tod_endgame_entrance e = {
        .kind = TOD_ENTRANCE_PORTAL, .target_depth = item->waystone_depth ? item->waystone_depth : 1u,
        .label = "Waystone Rift"
    };
    tod_rng rng = g->endgame_rng;
    tod_endgame_pick_floor_level(&g->world_ini, &rng, e.kind, e.target_depth, e.dest_level);
    e.seed = tod_rng_next_u64(&rng);
    if (!follow_endgame_entrance(g, &e))
        return -1;
    memset(item, 0, sizeof *item);
    item_set_codex_defaults(item);
    return 0;
}

static tod_game_loot *free_loot_slot(tod_game *g)
{
    for (size_t i = 0; i < TOD_GAME_MAX_LOOT; ++i)
        if (!g->loot[i].active)
            return &g->loot[i];
    return NULL;
}

static void enrich_loot(tod_game *g, tod_game_loot *loot, bool boss)
{
    uint64_t roll = tod_rng_uniform_u64(&g->endgame_rng, 100);
    loot->bonus_dmg = 0;
    loot->bonus_arm = 0;
    if (boss || roll < 5) {
        loot->kind = TOD_LOOT_UBER_FRAGMENT;
        loot->rarity = TOD_RARITY_UBER_FRAGMENT;
        copy_text(loot->name, sizeof loot->name, "Uber Fragment");
    } else if (roll < 30) {
        loot->kind = TOD_LOOT_WAYSTONE;
        loot->rarity = TOD_RARITY_WAYSTONE;
        loot->waystone_depth = g->dungeon_depth ? g->dungeon_depth : 1;
        copy_text(loot->name, sizeof loot->name, "Waystone");
    } else if (roll < 60) {
        loot->kind = TOD_LOOT_COMPONENT;
        loot->rarity = TOD_RARITY_COMPONENT;
        copy_text(loot->name, sizeof loot->name, "Demon Core");
    } else {
        uint8_t id = (uint8_t)tod_rng_uniform_u64(&g->endgame_rng, tod_endgame_codex_count());
        const tod_endgame_codex_def *def = tod_endgame_codex_get(id);
        loot->kind = (tod_loot_kind)def->kind;
        loot->rarity = def->rarity;
        loot->codex_id = id;
        loot->bonus_dmg = def->bonus_dmg;
        loot->bonus_arm = def->bonus_arm;
        loot->value = loot->kind == TOD_LOOT_ARMOR ? def->bonus_arm : def->bonus_dmg;
        copy_text(loot->name, sizeof loot->name, def->name);
        copy_text(loot->affix_tag, sizeof loot->affix_tag, def->affix_tag);
        tod_endgame_codex_record(g->profile, id);
    }
    loot->amount = 1;
}

int32_t tod_game_resist_damage(const tod_status_effects *status, tod_element elem, int32_t dmg)
{
    if (dmg <= 0) return 0;
    int32_t resist = elem >= 0 && elem < TOD_ELEM_COUNT ? status->resist[elem] : 0;
    resist = (int32_t)clamp64(resist, -50, 75);
    int64_t value = (int64_t)dmg * (100 - resist) / 100;
    if (status->shock_ticks && elem != TOD_ELEM_PHYSICAL) value = value * 125 / 100;
    return (int32_t)clamp64(value, 1, INT32_MAX);
}

void tod_game_damage_hero_elem(tod_game *g, tod_game_hero *h, int32_t dmg, tod_element elem)
{
    tod_status_effects status = h->status;
    size_t owner = TOD_GAME_ROSTER_MAX;
    for (size_t i = 0; i < TOD_GAME_PARTY; ++i) if (h == &g->party[i]) owner = i;
    for (size_t i = 0; i < TOD_GAME_RESERVES; ++i) if (h == &g->reserves[i]) owner = i + TOD_GAME_PARTY;
    if (owner < TOD_GAME_ROSTER_MAX) {
        for (size_t i = 0; i < TOD_GAME_INV_MAX; ++i) {
            tod_game_item *it = &g->inv[i];
            if (it->occupied && it->equipped_by == (int8_t)owner && item_effective_slot(it) == TOD_SLOT_AMULET &&
                (!it->max_durability || it->durability))
                for (size_t e = 1; e < TOD_ELEM_COUNT; ++e)
                    status.resist[e] = (int8_t)clamp64((int)status.resist[e] + 5, INT8_MIN, INT8_MAX);
        }
        if (++h->wear_def_ctr >= 10) {
            h->wear_def_ctr = 0;
            bool gear_broken = false;
            for (size_t i = 0; i < TOD_GAME_INV_MAX; ++i) {
                tod_game_item *it = &g->inv[i];
                uint8_t slot = item_effective_slot(it);
                if (it->occupied && it->equipped_by == (int8_t)owner && slot > TOD_SLOT_WEAPON &&
                    slot < TOD_EQUIP_SLOT_COUNT && it->durability) {
                    if (--it->durability == 0) gear_broken = true;
                }
            }
            if (gear_broken) tod_game_recompute_hero_gear(g, owner);
        }
    }
    dmg = tod_game_resist_damage(&status, elem, dmg);
    if (h->status.shield_ticks && h->status.shield_power > 0) {
        int32_t absorbed = dmg < h->status.shield_power ? dmg : h->status.shield_power;
        dmg -= absorbed; h->status.shield_power -= absorbed;
    }
    h->hp = add_stat(h->hp, -(int64_t)dmg);
    h->alive = h->hp > 0;
}

void tod_game_damage_actor_elem(tod_game *g, size_t hero_idx, size_t actor_idx, int32_t dmg, tod_element elem)
{
    static const char *const names[] = {"Gold", "Health Potion", "Ki Potion", "Sword", "Bow", "Armor"};
    tod_game_actor *a = &g->actors[actor_idx];
    tod_game_hero *h = &g->party[hero_idx];
    if (!a->active || !a->alive) return;
    dmg = tod_game_resist_damage(&a->status, elem, dmg);
    a->hp = add_stat(a->hp, -(int64_t)dmg);
    a->hit_stun = 6;
    a->attack_cd = a->anim_tick = 0;
    a->anim = TOD_ANIM_HIT;
    if (dmg > 0)
        push_actor_audio(g, TOD_AUD_EV_HIT, a);
    push_popup(g, px(a->x), offset_px(px(a->y), -24), dmg, dmg >= 28, false);
    if (a->hp > 0)
        return;

    a->alive = false;
    a->anim = TOD_ANIM_DEATH;
    push_actor_audio(g, TOD_AUD_EV_DEATH, a);
    ++g->kills;
    tod_quests_on_kill_named(g, a->id, a->display_name);
    char msg[96];
    (void)snprintf(msg, sizeof msg, "%s defeated!", a->display_name);
    tod_game_push_msg(g, msg);
    h->xp = add_stat(h->xp, a->xp_reward);
    while (h->next_xp > 0 && h->next_xp < INT32_MAX && h->xp >= h->next_xp) {
        h->level = add_stat(h->level, 1);
        if (h->spell_points < 99) ++h->spell_points;
        h->stat_points = h->stat_points > UINT16_MAX - 5 ? UINT16_MAX : (uint16_t)(h->stat_points + 5);
        h->next_xp = add_stat(h->next_xp, (int64_t)h->level * 100);
        h->max_hp = add_stat(h->max_hp, 25);
        h->hp = h->max_hp;
        if (h->ki_max_cap <= 0 || h->max_ki < h->ki_max_cap) {
            h->max_ki = add_stat(h->max_ki, 10);
            if (h->ki_max_cap > 0 && h->max_ki > h->ki_max_cap) h->max_ki = h->ki_max_cap;
        }
        h->ki = h->max_ki;
        if (h->str_max <= 0 || h->str < h->str_max) {
            h->str = add_stat(h->str, 3);
            if (h->str_max > 0 && h->str > h->str_max) h->str = h->str_max;
        }
        h->base_weapon_min = add_stat(h->base_weapon_min, 2);
        h->base_weapon_max = add_stat(h->base_weapon_max, 3);
        tod_game_recompute_hero_gear(g, (size_t)(h - g->party));
        push_hero_audio(g, TOD_AUD_EV_LEVEL_UP, h);
        (void)snprintf(msg, sizeof msg, "%s reached level %" PRId32 "!",
                       h->display_name, h->level);
        tod_game_push_msg(g, msg);
    }
    if (g->endgame_enabled) {
        g->mastery_xp = g->mastery_xp > UINT32_MAX - 35u ? UINT32_MAX : g->mastery_xp + 35u;
        uint32_t ranks = g->mastery_xp / 150u;
        g->mastery_rank += ranks > UINT32_MAX - g->mastery_rank ? UINT32_MAX - g->mastery_rank : ranks;
        g->mastery_xp %= 150u;
    }
    tod_game_loot *loot = free_loot_slot(g);
    if (loot) {
        tod_loot_kind kind = (tod_loot_kind)roll_range(g, TOD_LOOT_GOLD, TOD_LOOT_ARMOR);
        int32_t amount = kind == TOD_LOOT_GOLD ? roll_range(g, 8, 24) : 1;
        *loot = (tod_game_loot){
            .active = true, .kind = kind, .x = px(a->x), .y = px(a->y),
            .amount = amount, .value = 5, .codex_id = UINT8_MAX,
            .bonus_dmg = (kind == TOD_LOOT_SWORD || kind == TOD_LOOT_BOW) ? 5 : 0,
            .bonus_arm = (kind == TOD_LOOT_ARMOR) ? 5 : 0
        };
        copy_text(loot->name, sizeof loot->name, names[kind]);
        if (g->endgame_enabled && (a->elite_tier > 0 || g->in_procedural_dungeon))
            enrich_loot(g, loot, a->elite_tier > 1);
        if (loot->kind == TOD_LOOT_ARMOR) {
            static const char *const armor_names[] = {"Kabuto Helm", "O-Yoroi Plate", "Kote Bracers", "Suneate Greaves", "Jade Talisman"};
            loot->equip_slot = (uint8_t)(TOD_SLOT_HEAD + tod_rng_uniform_u64(&g->rng, 5));
            copy_text(loot->name, sizeof loot->name, armor_names[loot->equip_slot - TOD_SLOT_HEAD]);
        }
    }
}

static void damage_actor(tod_game *g, size_t hero_idx, size_t actor_idx, int32_t dmg)
{
    tod_game_damage_actor_elem(g, hero_idx, actor_idx, dmg, TOD_ELEM_PHYSICAL);
}

static int32_t nearest_hostile(const tod_game *g, int64_t x, int64_t y, uint32_t range,
                               bool require_los)
{
    int32_t found = -1;
    for (size_t i = 0; i < g->actor_count; ++i) {
        const tod_game_actor *a = &g->actors[i];
        if (!a->active || !a->alive || !a->hostile)
            continue;
        if (!within_box_px(x, y, a->x, a->y, range))
            continue;
        uint32_t d = dist_px(x, y, a->x, a->y);
        if (d <= range && (found < 0 || d < range) &&
            (!require_los || segment_step_open(g, x, y, a->x, a->y))) {
            found = (int32_t)i;
            range = d;
        }
    }
    return found;
}

static void pickup_loot(tod_game *g, const tod_game_hero *h, bool consumables_only)
{
    for (size_t i = 0; i < TOD_GAME_MAX_LOOT; ++i) {
        tod_game_loot *loot = &g->loot[i];
        if (!loot->active || !within_box_px(h->x, h->y, (int64_t)loot->x * FP,
                                             (int64_t)loot->y * FP, consumables_only ? 42u : 36u) ||
            dist_px(h->x, h->y, (int64_t)loot->x * FP,
                                     (int64_t)loot->y * FP) > (consumables_only ? 42u : 36u))
            continue;
        int32_t *count = NULL;
        switch (loot->kind) {
        case TOD_LOOT_GOLD: count = &g->gold; break;
        case TOD_LOOT_HP_POTION: count = &g->health_potions; break;
        case TOD_LOOT_KI_POTION: count = &g->ki_potions; break;
        case TOD_LOOT_ANTIDOTE: count = &g->antidote_potions; break;
        case TOD_LOOT_RESTORATIVE: count = &g->restorative_potions; break;
        default: break;
        }
        if (count) {
            *count = add_stat(*count, loot->amount);
            loot->active = false;
            push_audio_event(g, TOD_AUD_EV_PICKUP, h->id, h->armor_tier, h->weapon_slot,
                             loot->x, loot->y);
            continue;
        }
        if (consumables_only || loot->kind < TOD_LOOT_SWORD || loot->kind > TOD_LOOT_UBER_FRAGMENT)
            continue;
        for (size_t j = 0; j < TOD_GAME_INV_MAX; ++j) {
            tod_game_item *item = &g->inv[j];
            if (item->occupied)
                continue;
            int32_t bonus_dmg = loot->bonus_dmg, bonus_arm = loot->bonus_arm;
            if (bonus_dmg == 0 && bonus_arm == 0 && loot->value > 0) {
                bonus_dmg = loot->kind <= TOD_LOOT_BOW ? loot->value : 0;
                bonus_arm = (loot->kind == TOD_LOOT_ARMOR) ? loot->value : 0;
            }
            *item = (tod_game_item){
                .occupied = true, .kind = loot->kind, .value = loot->value, .equipped_by = -1,
                .durability = 100, .max_durability = 100,
                .equip_slot = loot->equip_slot, .req_str = loot->req_str,
                .req_dex = loot->req_dex, .req_level = loot->req_level,
                .bonus_dmg = bonus_dmg, .bonus_arm = bonus_arm, .rarity = loot->rarity,
                .waystone_depth = loot->waystone_depth, .codex_id = loot->codex_id
            };
            copy_text(item->name, sizeof item->name, loot->name);
            copy_text(item->affix_tag, sizeof item->affix_tag, loot->affix_tag);
            if (loot->codex_id < tod_endgame_codex_count())
                tod_endgame_codex_record(g->profile, loot->codex_id);
            loot->active = false;
            push_audio_event(g, TOD_AUD_EV_PICKUP, h->id, h->armor_tier, h->weapon_slot,
                             loot->x, loot->y);
            break;
        }
    }
}

static void equip_item(tod_game *g, int idx, uint8_t target)
{
    if (idx < 0 || idx >= TOD_GAME_INV_MAX)
        return;
    tod_game_item *item = &g->inv[idx];
    if (!item->occupied || item->kind < TOD_LOOT_SWORD || item->kind > TOD_LOOT_ARMOR)
        return;
    size_t owner = (target >= 1 && target <= TOD_GAME_PARTY) ? (size_t)(target - 1) : living_actor_owner(g);
    tod_game_hero *h = &g->party[owner];
    if (!h->alive)
        return;
    uint8_t slot = item_effective_slot(item);
    if (slot >= TOD_EQUIP_SLOT_COUNT) return;
    if (h->str < item->req_str || h->dex < item->req_dex || h->level < item->req_level) {
        tod_game_push_msg(g, "Requirements not met: STR/DEX/Lv");
        return;
    }
    int8_t prev_owner = item->equipped_by;
    for (size_t i = 0; i < TOD_GAME_INV_MAX; ++i) {
        tod_game_item *old = &g->inv[i];
        if (old->occupied && old->equipped_by == (int8_t)owner &&
            item_effective_slot(old) == slot) {
            old->equipped_by = -1;
        }
    }
    item->equip_slot = slot;
    item->equipped_by = (int8_t)owner;
    if (prev_owner >= 0 && prev_owner < TOD_GAME_ROSTER_MAX && prev_owner != (int8_t)owner)
        tod_game_recompute_hero_gear(g, (size_t)prev_owner);
    tod_game_recompute_hero_gear(g, owner);
    push_hero_audio(g, TOD_AUD_EV_EQUIP, h);
}

static void aim_step(int64_t *dx, int64_t *dy, uint32_t distance, int32_t speed)
{
    if (distance > (uint32_t)speed) {
        *dx = *dx * speed / distance;
        *dy = *dy * speed / distance;
    }
}

static tod_actor_anim move_toward(const tod_game *g, int64_t *x, int64_t *y, uint8_t *facing,
                                  int64_t tx, int64_t ty, int32_t speed)
{
    int64_t dx = tx - *x, dy = ty - *y;
    aim_step(&dx, &dy, dist_px(*x, *y, tx, ty), speed);
    *facing = tod_anim_dir8_from_screen_delta(dx, dy, *facing);
    return tod_game_step_pos(g, x, y, dx, dy) ? TOD_ANIM_RUN : TOD_ANIM_NEUTRAL;
}

static tod_element ranged_element(const tod_game *g, size_t i)
{
    static const char *const tags[] = {"Fire", "Water", "Earth", "Lightning", "Dark"};
    const tod_game_hero *h = &g->party[i];
    for (size_t j = 0; j < TOD_GAME_INV_MAX; ++j) {
        const tod_game_item *it = &g->inv[j];
        if (!it->occupied || it->equipped_by != (int8_t)i || item_effective_slot(it) != TOD_SLOT_WEAPON || !it->durability) continue;
        for (size_t k = 0; k < sizeof tags / sizeof tags[0]; ++k)
            if (strstr(it->name, tags[k]) || strstr(it->affix_tag, tags[k])) return (tod_element)(TOD_ELEM_FIRE + k);
        if (it->bonus_dmg >= 6 || strstr(it->name, "Socketed") || strstr(it->affix_tag, "Socketed") ||
            strstr(it->name, "Reforged") || strstr(it->affix_tag, "Reforged")) return TOD_ELEM_FIRE;
        break;
    }
    if (h->status.haste_ticks) return TOD_ELEM_LIGHTNING;
    if (h->status.shield_ticks) return TOD_ELEM_EARTH;
    return TOD_ELEM_PHYSICAL;
}

static void hero_strike(tod_game *g, size_t i, int32_t target, uint32_t distance)
{
    tod_game_hero *h = &g->party[i];
    if (++h->wear_atk_ctr >= 8) {
        h->wear_atk_ctr = 0;
        for (size_t j = 0; j < TOD_GAME_INV_MAX; ++j) {
            tod_game_item *it = &g->inv[j];
            if (it->occupied && it->equipped_by == (int8_t)i && item_effective_slot(it) == TOD_SLOT_WEAPON && it->durability) {
                if (--it->durability == 0) tod_game_recompute_hero_gear(g, i);
                break;
            }
        }
    }
    int32_t dmg = roll_range(g, h->weapon_min, h->weapon_max);
    if (!h->is_ranged) {
        if (target >= 0 && (size_t)target < g->actor_count &&
            segment_step_open(g, h->x, h->y, g->actors[target].x, g->actors[target].y))
            damage_actor(g, i, (size_t)target, dmg);
        return;
    }
    static const int8_t direction[8][2] = {
        [TOD_DIR8_S] = {0, 1}, [TOD_DIR8_SW] = {-1, 1},
        [TOD_DIR8_W] = {-1, 0}, [TOD_DIR8_NW] = {-1, -1},
        [TOD_DIR8_N] = {0, -1}, [TOD_DIR8_NE] = {1, -1},
        [TOD_DIR8_E] = {1, 0}, [TOD_DIR8_SE] = {1, 1}
    };
    for (size_t j = 0; j < TOD_GAME_MAX_PROJ; ++j) {
        tod_game_proj *p = &g->projs[j];
        if (p->active)
            continue;
        int64_t dx, dy;
        if (target >= 0) {
            dx = g->actors[target].x - h->x;
            dy = g->actors[target].y - h->y;
            aim_step(&dx, &dy, distance, 14);
        } else {
            const int8_t *dir = direction[h->facing & 7u];
            int32_t stride = 14 * (dir[0] && dir[1] ? 46341 : FP);
            dx = dir[0] * stride;
            dy = dir[1] * stride;
        }
        *p = (tod_game_proj){.active = true, .from_party = true, .x = h->x, .y = h->y, .vx = dx, .vy = dy, .damage = dmg, .ttl = 24, .owner_hero = (uint8_t)i};
        p->element = (uint8_t)ranged_element(g, i);
        p->burn_ticks = p->element == TOD_ELEM_FIRE ? 60 : 0;
        p->freeze_ticks = p->element == TOD_ELEM_WATER ? 45 : 0;
        p->shock_ticks = p->element == TOD_ELEM_LIGHTNING ? 60 : 0;
        break;
    }
}

static bool animate(tod_actor_anim *anim, uint16_t *tick, uint16_t *stun,
                    uint16_t *attack, bool alive)
{
    if (*tick < UINT16_MAX)
        ++*tick;
    if (!alive)
        return true;
    if (*stun) {
        --*stun;
        return true;
    }
    if (*attack && --*attack)
        return true;
    if (*anim == TOD_ANIM_ATTACK || *anim == TOD_ANIM_HIT)
        *tick = 0;
    return false;
}

static bool is_container_res(const char *name)
{
    static const char *const words[] = {"barrel", "chest", "crate", "urn", "box", "jar"};
    for (; *name; ++name) for (size_t i = 0; i < sizeof words / sizeof words[0]; ++i) {
        size_t j = 0;
        while (words[i][j] && name[j] && tolower((unsigned char)name[j]) == words[i][j]) ++j;
        if (!words[i][j]) return true;
    }
    return false;
}

static bool open_container(tod_game *g, const tod_game_hero *h, int radius,
                           bool clicked, int32_t x, int32_t y)
{
    if (!g->level_loaded || !g->lex.sprites || !g->lex.resources) return false;
    const tod_world_lex_sprite *best = NULL;
    uint32_t best_dist = (uint32_t)radius + 1;
    for (size_t i = 0; i < g->lex.sprite_count; ++i) {
        const tod_world_lex_sprite *sp = &g->lex.sprites[i];
        if (sp->emlt_id < 0 || sp->emlt_id >= 512 || sp->emlt_state || sp->alt_state ||
            sp->res_idx >= g->lex.res_count || !is_container_res(g->lex.resources[sp->res_idx].name) ||
            (g->emlt_opened[(unsigned)sp->emlt_id >> 6] & (UINT64_C(1) << ((unsigned)sp->emlt_id & 63)))) continue;
        uint32_t d = dist_px(h->x, h->y, (int64_t)sp->x * FP, (int64_t)sp->y * FP);
        if (clicked && dist_px((int64_t)x * FP, (int64_t)y * FP, (int64_t)sp->x * FP, (int64_t)sp->y * FP) > 44) continue;
        int64_t tx = h->x, ty = h->y;
        if (d > 16) {
            tx += ((int64_t)sp->x * FP - h->x) * (d - 16) / d;
            ty += ((int64_t)sp->y * FP - h->y) * (d - 16) / d;
        }
        if (d < best_dist && segment_step_open(g, h->x, h->y, tx, ty)) {
            best = sp; best_dist = d;
        }
    }
    if (!best) return false;
    static const tod_loot_kind kinds[] = {TOD_LOOT_GOLD, TOD_LOOT_HP_POTION, TOD_LOOT_KI_POTION, TOD_LOOT_ANTIDOTE, TOD_LOOT_COMPONENT};
    static const char *const names[] = {"Gold", "Health Potion", "Ki Potion", "Antidote", "Component"};
    int count = roll_range(g, 1, 2);
    int free_slots = 0;
    for (size_t i = 0; i < TOD_GAME_MAX_LOOT; ++i)
        if (!g->loot[i].active) ++free_slots;
    if (free_slots < count) {
        tod_game_push_msg(g, "Ground too crowded to open container");
        return true;
    }
    g->emlt_opened[(unsigned)best->emlt_id >> 6] |= UINT64_C(1) << ((unsigned)best->emlt_id & 63);
    for (int i = 0; i < count; ++i) {
        tod_game_loot *loot = free_loot_slot(g);
        if (!loot) break;
        int k = roll_range(g, 0, 4);
        *loot = (tod_game_loot){.active=true, .kind=kinds[k], .x=best->x, .y=best->y,
                                .amount=k == 0 ? roll_range(g, 8, 24) : 1, .codex_id=UINT8_MAX};
        copy_text(loot->name, sizeof loot->name, names[k]);
    }
    const char *name = g->lex.resources[best->res_idx].name;
    bool barrel = false;
    for (const char *s = name; *s; ++s) if (tolower((unsigned char)*s) == 'b' && is_container_res(s) &&
        tolower((unsigned char)s[1]) == 'a' && tolower((unsigned char)s[2]) == 'r') { barrel = true; break; }
    tod_game_push_msg(g, barrel ? "Smashed barrel!" : "Opened chest!");
    push_audio_event(g, TOD_AUD_EV_PICKUP, h->id, h->armor_tier, h->weapon_slot, best->x, best->y);
    return true;
}

static bool open_nearby_emlt(tod_game *g, const tod_game_hero *h,
                             int32_t radius, bool doors_only)
{
    if (!g || !g->level_loaded)
        return false;
    if (!doors_only && open_container(g, h, radius, false, 0, 0)) return true;
    if (!g->lex.ocols) return false;
    int64_t best_d2 = (int64_t)radius * radius + 1;
    int32_t best_id = -1;
    int32_t best_x = 0, best_y = 0;
    int32_t hx = px(h->x), hy = px(h->y);
    bool best_door = false;
    for (size_t i = 0; i < g->lex.ocol_count; ++i) {
        const tod_world_lex_ocol *oc = &g->lex.ocols[i];
        if (oc->emlt_id < 0 || (size_t)oc->emlt_id >= 512u || oc->alt_state ||
            (oc->flags & 1u) == 0u || oc->vertex_count < 2u ||
            (doors_only && oc->vertex_count != 2u))
            continue;
        size_t w = (size_t)oc->emlt_id >> 6;
        uint64_t mask = 1ull << ((unsigned)oc->emlt_id & 63u);
        if ((g->emlt_opened[w] & mask) != 0u)
            continue;
        int32_t cx = hx < oc->min_x ? oc->min_x : (hx > oc->max_x ? oc->max_x : hx);
        int32_t cy = hy < oc->min_y ? oc->min_y : (hy > oc->max_y ? oc->max_y : hy);
        int64_t dx = (int64_t)hx - cx, dy = (int64_t)hy - cy;
        int64_t d2 = dx * dx + dy * dy;
        if (d2 < best_d2) {
            best_d2 = d2;
            best_id = oc->emlt_id;
            best_x = cx;
            best_y = cy;
            best_door = oc->vertex_count == 2u;
        }
    }
    if (best_id < 0)
        return false;
    g->emlt_opened[(size_t)best_id >> 6] |= 1ull << ((unsigned)best_id & 63u);
    tod_game_push_msg(g, best_door ? "Opened door" : "Cleared obstacle");
    if (best_door)
        push_audio_event(g, TOD_AUD_EV_DOOR, h->id, h->armor_tier, h->weapon_slot,
                         best_x, best_y);
    return true;
}

static void tick_hero(tod_game *g, size_t i, const tod_game_cmd *cmd)
{
    tod_game_hero *h = &g->party[i];
    const bool shared = g->coop_players > 1;
    const int owner = g->coop.cam_owner;
    const tod_game_hero *lead =
        &g->party[shared && owner >= 0 && owner < TOD_GAME_PARTY ? owner : g->active_hero];
    bool busy = animate(&h->anim, &h->anim_tick, &h->hit_stun, &h->attack_cd, h->alive);
    if (!h->alive || (h->anim == TOD_ANIM_HIT && busy))
        return;

    int32_t target = h->target_actor;
    if (target >= 0 && ((size_t)target >= g->actor_count || !g->actors[target].alive ||
                        !g->actors[target].active || !g->actors[target].hostile))
        target = -1;
    const bool active = shared ? i == 0 : i == g->active_hero;
    const bool human = shared ? i < g->coop_players : active;
    const bool manual_attack = !busy && (active ? cmd->attack_pressed : human && cmd->seat_attack[i]);
    if (!busy && !active && human)
        target = -1;
    if (manual_attack && cmd->pad_target_valid[i] &&
        cmd->pad_target[i] >= 0 && (size_t)cmd->pad_target[i] < g->actor_count &&
        g->actors[cmd->pad_target[i]].active && g->actors[cmd->pad_target[i]].alive &&
        g->actors[cmd->pad_target[i]].hostile)
        target = cmd->pad_target[i];
    if (!busy && !human && !g->ai_hook)
        target = nearest_hostile(g, h->x, h->y, 200, false);
    else if (manual_attack && target < 0 && !h->is_ranged)
        target = nearest_hostile(g, h->x, h->y, (uint32_t)h->range_px, true);
    h->target_actor = target;
    const tod_game_actor *a = target >= 0 ? &g->actors[target] : NULL;
    uint32_t d = a ? dist_px(h->x, h->y, a->x, a->y) : 0;
    bool in_range = a && d <= (uint32_t)h->range_px && segment_step_open(g, h->x, h->y, a->x, a->y);
    if (in_range || (busy && (a || h->anim == TOD_ANIM_ATTACK)) ||
        (manual_attack && !a)) {
        if (!busy) {
            if (manual_attack && in_range)
                clear_move(h);
            h->anim_tick = 0;
            h->attack_cd = ATTACK_TICKS;
            h->attack_did_hit = false;
            push_hero_audio(g, TOD_AUD_EV_ATTACK, h);
        }
        if (a)
            h->facing = tod_anim_dir8_from_screen_delta(a->x - h->x, a->y - h->y, h->facing);
        if (!h->attack_did_hit && h->anim_tick >= clamp64(h->attack_hit_frame, 0, ATTACK_TICKS - 1)) {
            h->attack_did_hit = true;
            if (in_range || (!a && h->is_ranged))
                hero_strike(g, i, target, d);
            else if (!a && !h->is_ranged)
                open_nearby_emlt(g, h, 64, false);
        }
        h->anim = TOD_ANIM_ATTACK;
        return;
    }

    if (!human && g->ai_hook) return;
    tod_actor_anim anim = TOD_ANIM_NEUTRAL;
    if (a) {
        if (h->path_idx >= h->path_len || (g->tick & 15u) == 0u) {
            size_t len = 0;
            if (tod_game_find_path(g, px(h->x), px(h->y), px(a->x), px(a->y),
                                   h->path, TOD_GAME_MAX_PATH, &len) == 0) {
                h->path_len = (uint8_t)len;
                h->path_idx = 0;
            } else {
                h->path_len = 0;
            }
        }
        if (h->path_idx < h->path_len) {
            int64_t wx = (int64_t)h->path[h->path_idx].x * FP;
            int64_t wy = (int64_t)h->path[h->path_idx].y * FP;
            anim = move_toward(g, &h->x, &h->y, &h->facing, wx, wy, h->speed_px);
            if (dist_px(h->x, h->y, wx, wy) <= 12u || anim == TOD_ANIM_NEUTRAL)
                ++h->path_idx;
        }
        if (h->path_len == 0)
            anim = move_toward(g, &h->x, &h->y, &h->facing, a->x, a->y, h->speed_px);
    } else if (busy) {
        return;
    } else if (!human) {
        size_t slot = (i + TOD_GAME_PARTY - g->active_hero) % TOD_GAME_PARTY;
        if (dist_px(h->x, h->y, lead->x, lead->y) > 72)
            anim = move_toward(g, &h->x, &h->y, &h->facing,
                               lead->x + formation[slot][0] * FP,
                               lead->y + formation[slot][1] * FP, h->speed_px);
    } else if (active ? cmd->move_dx || cmd->move_dy : cmd->seat_move_dx[i] || cmd->seat_move_dy[i]) {
        int64_t dx = clamp64(active ? cmd->move_dx : cmd->seat_move_dx[i], -1, 1);
        int64_t dy = clamp64(active ? cmd->move_dy : cmd->seat_move_dy[i], -1, 1);
        int64_t stride = (int64_t)h->speed_px * (dx && dy ? 46341 : FP);
        h->facing = tod_anim_dir8_from_screen_delta(dx, dy, h->facing);
        anim = tod_game_step_pos(g, &h->x, &h->y, dx * stride, dy * stride) ? TOD_ANIM_RUN : TOD_ANIM_NEUTRAL;
        if (anim == TOD_ANIM_NEUTRAL && g->level_loaded &&
            open_nearby_emlt(g, h, 28, true))
            anim = tod_game_step_pos(g, &h->x, &h->y, dx * stride, dy * stride) ? TOD_ANIM_RUN : TOD_ANIM_NEUTRAL;
    } else if (active && h->has_move_target) {
        bool waypoint = h->path_idx < h->path_len;
        int64_t tx = (int64_t)(waypoint ? h->path[h->path_idx].x : h->target_x) * FP;
        int64_t ty = (int64_t)(waypoint ? h->path[h->path_idx].y : h->target_y) * FP;
        anim = move_toward(g, &h->x, &h->y, &h->facing, tx, ty, h->speed_px);
        if (anim == TOD_ANIM_NEUTRAL && g->level_loaded &&
            open_nearby_emlt(g, h, 28, true))
            anim = move_toward(g, &h->x, &h->y, &h->facing, tx, ty, h->speed_px);
        if ((anim == TOD_ANIM_NEUTRAL || (h->x == tx && h->y == ty)) &&
            (!waypoint || ++h->path_idx == h->path_len))
            clear_move(h);
    }
    if (h->anim != anim)
        h->anim_tick = 0;
    h->anim = anim;
}

static void tick_hostile(tod_game *g, tod_game_actor *a)
{
    if (!a->active)
        return;
    bool busy = animate(&a->anim, &a->anim_tick, &a->hit_stun, &a->attack_cd, a->alive);
    if (!a->alive || !a->hostile || (a->anim == TOD_ANIM_HIT && busy))
        return;

    tod_game_hero *h = NULL;
    uint32_t range = a->status.terror_ticks ? UINT32_MAX : 280;
    for (size_t i = 0; i < TOD_GAME_PARTY; ++i) {
        tod_game_hero *hero = &g->party[i];
        if (!hero->alive || !within_box_px(a->x, a->y, hero->x, hero->y, range))
            continue;
        uint32_t d = dist_px(a->x, a->y, hero->x, hero->y);
        if (d <= range && (!h || d < range)) {
            h = hero;
            range = d;
        }
    }
    if (a->status.freeze_ticks) return;
    if (a->status.terror_ticks) {
        if (h) {
            int64_t dx = a->x - h->x, dy = a->y - h->y;
            uint32_t len = dist_px(a->x, a->y, h->x, h->y);
            if (len) (void)tod_game_step_pos(g, &a->x, &a->y, dx / (int64_t)len * a->speed_px, dy / (int64_t)len * a->speed_px);
        }
        return;
    }
    tod_actor_anim anim = TOD_ANIM_NEUTRAL;
    bool can_strike = h && range <= (uint32_t)a->range_px && segment_step_open(g, a->x, a->y, h->x, h->y);
    if (can_strike || (h && busy)) {
        if (!busy) {
            a->attack_cd = ATTACK_TICKS;
            a->anim_tick = 0;
            a->attack_did_hit = false;
            push_actor_audio(g, TOD_AUD_EV_ATTACK, a);
        }
        a->facing = tod_anim_dir8_from_screen_delta(h->x - a->x, h->y - a->y, a->facing);
        if (!a->attack_did_hit && a->anim_tick >= clamp64(a->attack_hit_frame, 0, ATTACK_TICKS - 1)) {
            a->attack_did_hit = true;
            if (can_strike) {
                int64_t dmg = (int64_t)roll_range(g, a->dmg_min, a->dmg_max) - h->armor_def / 3;
                dmg = clamp64(dmg, 1, INT32_MAX);
                tod_game_damage_hero_elem(g, h, (int32_t)dmg, TOD_ELEM_PHYSICAL);
                if (h->status.reflect_ticks && h->status.reflect_pct)
                    tod_game_damage_actor_elem(g, (size_t)(h - g->party), (size_t)(a - g->actors),
                        (int32_t)clamp64((dmg * h->status.reflect_pct + 99) / 100, 0, INT32_MAX), TOD_ELEM_PHYSICAL);
                if (a->alive && g->endgame_enabled && (a->affix_mask & TOD_AFFIX_VAMPIRIC) && a->hp < a->max_hp)
                    a->hp = add_stat(a->hp, clamp64(dmg / 2, 1, a->max_hp - a->hp));
                h->anim_tick = h->attack_cd = 0;
                h->alive = h->hp > 0;
                h->hit_stun = h->alive ? 6 : 0;
                h->anim = h->alive ? TOD_ANIM_HIT : TOD_ANIM_DEATH;
                push_hero_audio(g, TOD_AUD_EV_HIT, h);
                if (!h->alive)
                    push_hero_audio(g, TOD_AUD_EV_DEATH, h);
            }
        }
        if (!a->alive) return;
        anim = TOD_ANIM_ATTACK;
    } else if (busy) {
        return;
    } else if (h) {
        anim = move_toward(g, &a->x, &a->y, &a->facing, h->x, h->y, a->speed_px);
    }
    if (a->anim != anim)
        a->anim_tick = 0;
    a->anim = anim;
}

static void tick_projectiles(tod_game *g)
{
    for (size_t i = 0; i < TOD_GAME_MAX_PROJ; ++i) {
        tod_game_proj *p = &g->projs[i];
        if (!p->active)
            continue;
        const int64_t ox = p->x, oy = p->y;
        p->x = clamp64(p->x + p->vx, (int64_t)INT32_MIN * FP, (int64_t)INT32_MAX * FP);
        p->y = clamp64(p->y + p->vy, (int64_t)INT32_MIN * FP, (int64_t)INT32_MAX * FP);
        if (!p->ttl || !--p->ttl || !segment_step_open(g, ox, oy, p->x, p->y)) {
            p->active = false;
            continue;
        }
        int32_t target = nearest_hostile(g, p->x, p->y, 28, true);
        if (target >= 0 && p->from_party && p->owner_hero < TOD_GAME_PARTY) {
            p->active = false;
            if (p->element != TOD_ELEM_PHYSICAL || p->aoe_radius || p->burn_ticks || p->freeze_ticks || p->shock_ticks || p->knockback_px || p->chains_left) {
                int64_t x = g->actors[target].x, y = g->actors[target].y;
                for (size_t j = 0; j < g->actor_count; ++j) {
                    tod_game_actor *a = &g->actors[j];
                    if (!a->active || !a->alive || !a->hostile ||
                        (j != (size_t)target && (!p->aoe_radius || !within_box_px(x, y, a->x, a->y, p->aoe_radius) ||
                                                 dist_px(x, y, a->x, a->y) > p->aoe_radius ||
                                                 !tod_game_segment_open(g, p->x, p->y, a->x, a->y)))) continue;
                    int32_t hp_before = a->hp;
                    tod_spells_apply_hit(g, p->owner_hero, a, (tod_element)p->element, p->damage,
                                         p->burn_ticks, p->freeze_ticks, p->shock_ticks, p->knockback_px, p->chains_left);
                    if (p->spell_id == TOD_SPELL_LEECH_HEALTH || p->spell_id == TOD_SPELL_LEECH_KI) {
                        int32_t dealt = hp_before - (a->hp > 0 ? a->hp : 0);
                        tod_game_hero *owner = &g->party[p->owner_hero];
                        int32_t *value = p->spell_id == TOD_SPELL_LEECH_HEALTH ? &owner->hp : &owner->ki;
                        int32_t cap = p->spell_id == TOD_SPELL_LEECH_HEALTH ? owner->max_hp : owner->max_ki;
                        if (owner->alive && *value < cap) *value = (int32_t)clamp64((int64_t)*value + dealt / 2, 0, cap);
                    }
                }
            } else damage_actor(g, p->owner_hero, (size_t)target, p->damage);
        } else if (!p->from_party && g->vfs) {
            for (size_t j = 0; j < TOD_GAME_PARTY; ++j) {
                tod_game_hero *hero = &g->party[j];
                if (!hero->alive || !within_box_px(p->x, p->y, hero->x, hero->y, 28) ||
                    dist_px(p->x, p->y, hero->x, hero->y) > 28 ||
                    !tod_game_segment_open(g, p->x, p->y, hero->x, hero->y)) continue;
                bool shielded = hero->status.shield_ticks && hero->status.shield_power > 0;
                tod_game_damage_hero_elem(g, hero, p->damage, (tod_element)p->element);
                if (p->element == TOD_ELEM_WATER && !shielded) {
                    hero->status.poison_ticks = 150; hero->status.poison_dmg = 2;
                }
                p->active = false;
                break;
            }
        }
    }
}

static void heal_hero(tod_game *g, tod_game_hero *h)
{
    int32_t healed = h->max_hp - h->hp;
    if (healed > 0) {
        h->hp = h->max_hp;
        push_popup(g, px(h->x), offset_px(px(h->y), -24), healed, false, true);
    }
}

static void use_endgame_prop(tod_game *g, tod_endgame_prop *prop)
{
    switch (prop->kind) {
    case TOD_PROP_CHEST: {
        tod_game_loot *loot = free_loot_slot(g);
        if (!loot)
            return;
        *loot = (tod_game_loot){
            .active = true, .x = prop->x, .y = prop->y, .value = 5, .codex_id = UINT8_MAX,
            .bonus_dmg = 0, .bonus_arm = 0
        };
        tod_game_loot *gold = free_loot_slot(g);
        if (!gold) {
            loot->active = false;
            return;
        }
        enrich_loot(g, loot, false);
        *gold = (tod_game_loot){
            .active = true, .kind = TOD_LOOT_GOLD, .x = offset_px(prop->x, 12), .y = prop->y,
            .amount = roll_range(g, 24, 48), .codex_id = UINT8_MAX, .name = "Gold"
        };
        break;
    }
    case TOD_PROP_HEAL_SHRINE:
        for (size_t i = 0; i < TOD_GAME_PARTY; ++i)
            if (g->party[i].alive)
                heal_hero(g, &g->party[i]);
        break;
    case TOD_PROP_FRENZY_SHRINE:
        for (size_t i = 0; i < TOD_GAME_PARTY; ++i) {
            tod_game_hero *hero = &g->party[i];
            if (!hero->alive)
                continue;
            hero->ki = hero->max_ki;
            hero->base_weapon_min = add_stat(hero->base_weapon_min, 2);
            hero->base_weapon_max = add_stat(hero->base_weapon_max, 2);
            tod_game_recompute_hero_gear(g, i);
        }
        break;
    case TOD_PROP_CUBE_ALTAR:
        tod_game_push_msg(g, "[C] Cube: Upgrade components, reforge gear, craft waystone, open Uber");
        return;
    }
    prop->used = true;
}

static bool interact(tod_game *g, const tod_game_hero *h)
{
    if (g->endgame_enabled) {
        size_t closest = g->entrance_count;
        uint32_t range = 73;
        for (size_t i = 0; i < g->entrance_count; ++i) {
            const tod_endgame_entrance *e = &g->entrances[i];
            uint32_t distance = dist_px(h->x, h->y, (int64_t)e->x * FP, (int64_t)e->y * FP);
            if (e->active && distance < range) {
                closest = i;
                range = distance;
            }
        }
        if (closest < g->entrance_count)
            return enter_endgame_entrance(g, closest);

        tod_endgame_prop *prop = NULL;
        range = 65;
        for (size_t i = 0; i < g->prop_count; ++i) {
            tod_endgame_prop *p = &g->props[i];
            uint32_t distance = dist_px(h->x, h->y, (int64_t)p->x * FP, (int64_t)p->y * FP);
            if (p->active && !p->used && distance < range) {
                prop = p;
                range = distance;
            }
        }
        if (prop) {
            use_endgame_prop(g, prop);
            return false;
        }
    }
    for (size_t i = 0; i < g->lex.portal_count; ++i) {
        const tod_world_lex_portal *p = &g->lex.portals[i];
        if (!p->alt_state && p->dest_level[0] &&
            dist_px(h->x, h->y, (int64_t)p->x * FP, (int64_t)p->y * FP) <= 110) {
            (void)tod_game_change_level(g, p->dest_level, p->dest_point);
            return true;
        }
    }
    if (open_nearby_emlt(g, h, 76, false))
        return false;
    for (size_t i = 0; i < g->actor_count; ++i) {
        const tod_game_actor *a = &g->actors[i];
        if (a->active && a->alive && !a->hostile && dist_px(h->x, h->y, a->x, a->y) <= 100) {
            tod_quests_on_talk_npc_named(g, a->id, a->display_name);
            char msg[96];
            (void)snprintf(msg, sizeof msg, "%s: Greetings, samurai.", a->display_name);
            tod_game_push_msg(g, msg);
            break;
        }
    }
    return false;
}

static void tick_popups(tod_game *g)
{
    for (size_t i = 0; i < TOD_ENDGAME_DMG_POPUPS; ++i) {
        tod_endgame_dmg_popup *popup = &g->popups[i];
        if (popup->active && (!popup->ttl || !--popup->ttl))
            popup->active = false;
    }
}

static void transmute_inventory(tod_game *g, tod_cube_recipe recipe)
{
    if (recipe == TOD_CUBE_OPEN_UBER && g->uber_portal_open) {
        tod_game_push_msg(g, "Uber Lair Portal is already open");
        return;
    }

    tod_endgame_item_record records[TOD_GAME_INV_MAX];
    size_t slots[TOD_GAME_INV_MAX], count = 0;
    for (size_t i = 0; i < TOD_GAME_INV_MAX; ++i) {
        if (g->inv[i].occupied && g->inv[i].equipped_by < 0) {
            slots[count] = i;
            tod_game_item_to_record(&g->inv[i], &records[count++]);
        }
    }
    bool uber_ready;
    char msg[96];
    if (tod_endgame_cube_transmute(records, count, recipe, &g->endgame_rng,
                                   g->dungeon_depth, &uber_ready, msg, sizeof msg) == 0) {
        for (size_t i = 0; i < count; ++i)
            tod_game_item_from_record(&records[i], &g->inv[slots[i]]);
        const tod_game_hero *hero = &g->party[living_actor_owner(g)];
        push_hero_audio(g, TOD_AUD_EV_CUBE, hero);
        if (uber_ready && !g->uber_portal_open) {
            g->uber_portal_open = true;
            if (!g->in_procedural_dungeon) {
                add_uber_entrance(g, px(hero->x), px(hero->y));
            }
        }
    }
    tod_game_push_msg(g, msg);
}

static void transfer_stash(tod_game *g, int from_stash, int to_stash)
{
    if (!g->profile || g->hardcore_dead || g->clan_id == 0)
        return;
    if (g->profile->pending_tx.active) {
        tod_game_push_msg(g, "Pending vault recovery: load previous clan first");
        return;
    }
    if (from_stash > 0 && from_stash <= TOD_ENDGAME_STASH_MAX) {
        const tod_endgame_item_record *item = &g->profile->stash[from_stash - 1];
        for (size_t i = 0; item->occupied && i < TOD_GAME_INV_MAX; ++i) {
            if (g->inv[i].occupied)
                continue;
            tod_endgame_item_record rec = *item;
            uint64_t new_seq;
            if (tod_endgame_profile_begin_vault_tx(g->profile, g->clan_id, false,
                                                 (uint8_t)(from_stash - 1), (uint8_t)i,
                                                 NULL, &new_seq) == 0) {
                tod_game_item_from_record(&rec, &g->inv[i]);
                g->vault_seq = new_seq;
                return;
            }
            break;
        }
    }
    if (to_stash > 0 && to_stash <= TOD_GAME_INV_MAX) {
        tod_game_item *item = &g->inv[to_stash - 1];
        for (size_t i = 0; item->occupied && item->equipped_by < 0 && i < TOD_ENDGAME_STASH_MAX; ++i) {
            if (g->profile->stash[i].occupied)
                continue;
            tod_endgame_item_record rec = {.codex_id = UINT8_MAX};
            tod_game_item_to_record(item, &rec);
            uint64_t new_seq;
            if (tod_endgame_profile_begin_vault_tx(g->profile, g->clan_id, true,
                                                 (uint8_t)i, (uint8_t)(to_stash - 1),
                                                 &rec, &new_seq) == 0) {
                *item = (tod_game_item){.equipped_by = -1, .codex_id = UINT8_MAX};
                g->vault_seq = new_seq;
            }
            break;
        }
    }
}

static bool needs_restorative(const tod_game_hero *h)
{
    return h->hp < h->max_hp || h->ki < h->max_ki ||
           h->status.poison_ticks > 0 || h->status.burn_ticks > 0;
}

void tod_game_tick(tod_game *g, const tod_game_cmd *cmd)
{
    const tod_game_cmd idle = {.select_hero = -1, .equip_inv_idx = -1, .teleport_gate_idx = -1};
    if (!g)
        return;
    if (!cmd)
        cmd = &idle;
    if (g->coop_players > 1)
        g->active_hero = 0;
    ++g->tick;
    tod_quests_tick(&g->quests);
    if (cmd->dismiss_dialogue)
        tod_quests_dismiss_dialogue(&g->quests);
    tick_popups(g);
    if (g->hardcore_dead)
        return;
    if (g->coop_players > 1) {
        for (size_t i = 0; i < TOD_GAME_PARTY; ++i)
            g->coop.hero[i].flags = human_seat(g, i) && g->party[i].alive ? TOD_COOP_GUARDED : 0;
        if (g->coop.cam_owner < -1 || g->coop.cam_owner >= TOD_SIM_SEATS)
            g->coop.cam_owner = -1;
        tod_coop_camera_command(&g->coop, cmd->cam_request, cmd->cam_accept);
    }
    if (cmd->set_stance > 0 && cmd->set_stance <= TOD_STANCE_COUNT) {
        static const char *const names[] = {"Aggressive", "Neutral", "Defensive", "Hold"};
        g->ai.stance = (tod_ai_stance)(cmd->set_stance - 1);
        tod_game_push_msg(g, names[g->ai.stance]);
    }
    if (cmd->set_formation > 0 && cmd->set_formation <= TOD_FORM_COUNT) {
        static const char *const names[] = {"Wedge", "Line", "Box", "Spread"};
        g->ai.formation = (tod_ai_formation)(cmd->set_formation - 1);
        tod_game_push_msg(g, names[g->ai.formation]);
    }
    if (cmd->service_op)
        tod_services_exec(g, cmd->service_op, cmd->service_arg0, cmd->service_arg1);
    if (cmd->spend_stat >= TOD_STAT_STR && cmd->spend_stat <= TOD_STAT_KI &&
        cmd->spend_stat_hero <= TOD_GAME_PARTY)
        (void)tod_game_spend_stat_point(g, cmd->spend_stat_hero ? cmd->spend_stat_hero - 1 : g->active_hero,
                                        (tod_stat_kind)cmd->spend_stat);
    if (cmd->toggle_loot_highlight)
        g->loot_highlight = !g->loot_highlight;
    if (g->endgame_enabled) {
        if (cmd->reset_world_pressed) {
            tod_game_reset_world(g);
            return;
        }
        if (++g->terror_ticks >= TOD_ENDGAME_TERROR_PERIOD_TICKS) {
            g->terror_ticks = 0;
            ++g->terror_zone_idx;
        }
        if (cmd->cube_recipe > 0 && cmd->cube_recipe <= TOD_CUBE_OPEN_UBER + 1)
            transmute_inventory(g, (tod_cube_recipe)(cmd->cube_recipe - 1));
        if (cmd->stash_transfer_idx > 0 || cmd->inv_to_stash_idx > 0)
            transfer_stash(g, cmd->stash_transfer_idx, cmd->inv_to_stash_idx);
    }
    int idx = cmd->select_hero;
    if (g->coop_players <= 1 && idx >= 0 && idx < TOD_GAME_PARTY && g->party[idx].alive) {
        g->active_hero = (uint8_t)idx;
        g->selected_actor = g->party[idx].target_actor;
    }
    tod_game_hero *h = &g->party[g->active_hero];
    size_t actor_idx = (g->coop_players > 1 && !h->alive) ? living_actor_owner(g) : g->active_hero;
    tod_game_hero *actor = &g->party[actor_idx];
    if (g->coop_players > 1 && !h->alive)
        g->selected_actor = actor->alive && actor->target_actor >= 0 &&
                            (size_t)actor->target_actor < g->actor_count &&
                            g->actors[actor->target_actor].alive ? actor->target_actor : -1;
    if (cmd->select_spell_id && cmd->select_spell_id <= TOD_SPELL_COUNT)
        actor->selected_spell = cmd->select_spell_id - 1;
    if (cmd->upgrade_spell_id && cmd->upgrade_spell_id <= TOD_SPELL_COUNT)
        (void)tod_spells_upgrade(g, actor_idx, (tod_spell_id)(cmd->upgrade_spell_id - 1));
    if (cmd->cast_spell) {
        uint8_t id = cmd->cast_spell_id && cmd->cast_spell_id <= TOD_SPELL_COUNT ? cmd->cast_spell_id - 1 : actor->selected_spell;
        if (id < TOD_SPELL_COUNT) (void)tod_spells_cast(g, actor_idx, (tod_spell_id)id, cmd->cast_target_x, cmd->cast_target_y);
    }
    if (cmd->use_hp_potion && g->health_potions > 0) {
        tod_game_hero *oh = g->coop_players > 1 ? actor : &g->party[living_actor_owner(g)];
        if (g->coop_players > 1 && (!oh->alive || oh->hp >= oh->max_hp)) {
            for (size_t i = 0; i < TOD_GAME_PARTY; ++i) {
                if (!g->party[i].alive || g->party[i].hp >= g->party[i].max_hp) continue;
                oh = &g->party[i];
                break;
            }
        }
        if (oh->alive && oh->hp < oh->max_hp) {
            --g->health_potions;
            heal_hero(g, oh);
            push_hero_audio(g, TOD_AUD_EV_POTION, oh);
        }
    }
    if (cmd->use_ki_potion && g->ki_potions > 0) {
        tod_game_hero *oh = g->coop_players > 1 ? actor : &g->party[living_actor_owner(g)];
        if (g->coop_players > 1 && (!oh->alive || oh->ki >= oh->max_ki)) {
            for (size_t i = 0; i < TOD_GAME_PARTY; ++i) {
                if (!g->party[i].alive || g->party[i].ki >= g->party[i].max_ki) continue;
                oh = &g->party[i];
                break;
            }
        }
        if (oh->alive && oh->ki < oh->max_ki) {
            --g->ki_potions;
            oh->ki = oh->max_ki;
            push_hero_audio(g, TOD_AUD_EV_POTION, oh);
        }
    }
    if (cmd->use_antidote && g->antidote_potions > 0) {
        tod_game_hero *oh = actor;
        if (g->coop_players > 1 && (!oh->alive || !oh->status.poison_ticks)) {
            for (size_t i = 0; i < TOD_GAME_PARTY; ++i) {
                if (!g->party[i].alive || !g->party[i].status.poison_ticks) continue;
                oh = &g->party[i];
                break;
            }
        }
        if (oh->alive && (g->coop_players <= 1 || oh->status.poison_ticks)) {
            --g->antidote_potions;
            oh->status.poison_ticks = 0; oh->status.poison_dmg = 0;
            push_hero_audio(g, TOD_AUD_EV_POTION, oh);
            tod_game_push_msg(g, "Antidote used");
        }
    }
    if (cmd->use_restorative && g->restorative_potions > 0) {
        tod_game_hero *oh = actor;
        if (g->coop_players > 1 && (!oh->alive || !needs_restorative(oh))) {
            for (size_t i = 0; i < TOD_GAME_PARTY; ++i) {
                if (!g->party[i].alive || !needs_restorative(&g->party[i])) continue;
                oh = &g->party[i];
                break;
            }
        }
        if (oh->alive && (g->coop_players <= 1 || needs_restorative(oh))) {
            --g->restorative_potions;
            oh->hp = oh->max_hp; oh->ki = oh->max_ki;
            oh->status.poison_ticks = 0; oh->status.poison_dmg = 0;
            oh->status.burn_ticks = 0; oh->status.burn_dmg = 0;
            push_hero_audio(g, TOD_AUD_EV_POTION, oh);
            tod_game_push_msg(g, "Restorative used");
        }
    }
    equip_item(g, cmd->equip_inv_idx, cmd->equip_target);
    idx = cmd->teleport_gate_idx;
    if (idx >= 0 && (size_t)idx < g->gate_count) {
        (void)tod_game_change_level(g, g->gates[idx].level_name, g->gates[idx].point_name);
        return;
    }
    if (cmd->interact_pressed) {
        if (g->coop_players > 1) {
            for (size_t i = 0; i < TOD_GAME_PARTY; ++i)
                if (g->party[i].alive && interact(g, &g->party[i]))
                    return;
        } else if (h->alive && interact(g, h)) {
            return;
        }
    }
    if (h->alive) {
        if (cmd->click_world) {
            clear_move(h);
            h->target_actor = nearest_hostile(g, (int64_t)cmd->click_world_x * FP,
                                               (int64_t)cmd->click_world_y * FP, 44, false);
            if (h->target_actor < 0 && nearest_hostile(g, h->x, h->y, (uint32_t)h->range_px, true) < 0 &&
                open_container(g, h, 64, true, cmd->click_world_x, cmd->click_world_y)) {
                /* The click opened an adjacent container. */
            } else if (h->target_actor < 0) {
                size_t len = 0;
                h->target_x = cmd->click_world_x;
                h->target_y = cmd->click_world_y;
                if (tod_game_find_path(g, px(h->x), px(h->y), h->target_x, h->target_y,
                                       h->path, TOD_GAME_MAX_PATH, &len) == 0)
                    h->path_len = (uint8_t)len;
                h->has_move_target = true;
            }
        }
        if (cmd->move_dx || cmd->move_dy) {
            clear_move(h);
            h->target_actor = -1;
        }
    }
    if (cmd->pickup_pressed) {
        if (g->coop_players > 1) {
            for (size_t i = 0; i < TOD_GAME_PARTY; ++i)
                if (g->party[i].alive)
                    pickup_loot(g, &g->party[i], false);
        } else if (h->alive) {
            pickup_loot(g, h, false);
        }
    }

    for (size_t i = 0; i < TOD_GAME_PARTY; ++i)
        tick_hero(g, i, cmd);
    if (g->ai_hook) g->ai_hook(g);
    for (size_t i = 0; i < g->actor_count; ++i)
        tick_hostile(g, &g->actors[i]);
    if (!h->alive) {
        size_t first = 0;
        while (first < TOD_GAME_PARTY && !g->party[first].alive)
            ++first;
        if (first == TOD_GAME_PARTY) {
            if (g->endgame_enabled && g->hardcore_enabled) {
                g->hardcore_dead = true;
                if (g->profile && tod_endgame_profile_record_fallen(g->profile, g->clan_id) != 0) {
                    g->hardcore_ledger_error = true;
                    tod_game_push_msg(g, "Fatal: Hardcore Fallen Ledger full");
                }
                tod_game_push_msg(g, "Hardcore party fallen");
                return;
            }
            for (size_t i = 0; i < TOD_GAME_PARTY; ++i) {
                tod_game_hero *hero = &g->party[i];
                hero->alive = true;
                hero->hp = hero->max_hp / 2;
                hero->ki = hero->max_ki / 2;
                clear_move(hero);
                hero->target_actor = -1;
                hero->anim = TOD_ANIM_NEUTRAL;
                hero->anim_tick = hero->attack_cd = hero->hit_stun = 0;
                hero->attack_did_hit = false;
            }
            tod_game_push_msg(g, "Party revived at Shrine grace");
        } else if (g->coop_players <= 1) {
            g->active_hero = (uint8_t)first;
            h = &g->party[first];
        }
    }
    tick_projectiles(g);
    tod_spells_tick_statuses(g);
    if (cmd->auto_loot_mode == TOD_AUTOLOOT_CONSUMABLES ||
        cmd->auto_loot_mode == TOD_AUTOLOOT_LEGACY) {
        bool consumables_only = cmd->auto_loot_mode == TOD_AUTOLOOT_CONSUMABLES;
        for (size_t i = 0; i < TOD_GAME_PARTY; ++i)
            if (human_seat(g, i) && g->party[i].alive)
                pickup_loot(g, &g->party[i], consumables_only);
    }
    tick_coop(g, NULL);
    const tod_game_hero *sel = (g->coop_players > 1 && !h->alive) ? &g->party[living_actor_owner(g)] : h;
    g->selected_actor = sel->alive && sel->target_actor >= 0 && (size_t)sel->target_actor < g->actor_count &&
                        g->actors[sel->target_actor].alive ? sel->target_actor : -1;
    update_camera(g, false);
}

/* Shared character data loader for the reserve roster. */
void tod_game_init_reserve_character(tod_game *g, tod_game_hero *hero, const char *id)
{
    char_stats s = {20, 20, 20, 6, 12, 20, 6, true, 25, 150, 150, 150, 150, 500};
    memset(hero, 0, sizeof *hero);
    copy_text(hero->id, sizeof hero->id, id);
    copy_text(hero->display_name, sizeof hero->display_name, id);
    tod_xml_doc *doc = load_xml(g, "Config/Characters/Defaults/DefaultPC.xml.bin");
    read_character(doc, &s, NULL, 0);
    tod_xml_doc_free(doc);
    doc = load_character(g, id);
    read_character(doc, &s, hero->display_name, sizeof hero->display_name);
    tod_xml_doc_free(doc);
    hero->vit = s.vit; hero->str = s.str; hero->dex = s.dex;
    hero->charisma = s.charisma; hero->str_max = s.str_max; hero->dex_max = s.dex_max;
    hero->vit_max = s.vit_max; hero->cha_max = s.cha_max; hero->ki_max_cap = s.ki_max_cap;
    hero->hp = hero->max_hp = (int32_t)clamp64((int64_t)s.vit * 3 + 120, 1, 1000000);
    hero->ki = hero->max_ki = (int32_t)clamp64((int64_t)s.dex + 80, 0, 1000000);
    hero->weapon_min = (int32_t)clamp64((int64_t)s.min + 10 + s.str / 12, 0, 1000000);
    hero->weapon_max = (int32_t)clamp64((int64_t)(s.max > s.min ? s.max : s.min) + 14 + s.str / 10, 0, 1000000);
    hero->speed_px = (int32_t)clamp64(s.speed / 2, 5, 9);
    hero->armor_def = 5;
    hero->base_weapon_min = hero->weapon_min; hero->base_weapon_max = hero->weapon_max;
    hero->base_armor_def = hero->armor_def;
    hero->alive = true; hero->level = 1; hero->next_xp = 100;
    hero->attack_hit_frame = 6; hero->target_actor = -1; hero->weapon_class = TOD_WEAPON_SWORD;
    hero->base_weapon_class = hero->weapon_class;
    update_weapon(hero);
    tod_spells_init_hero(hero);
}
