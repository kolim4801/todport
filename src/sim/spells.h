/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef TOD_SIM_SPELLS_H
#define TOD_SIM_SPELLS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct tod_vfs tod_vfs;
typedef struct tod_game tod_game;
typedef struct tod_game_hero tod_game_hero;
typedef struct tod_game_actor tod_game_actor;

typedef enum tod_element {
    TOD_ELEM_PHYSICAL = 0, TOD_ELEM_FIRE, TOD_ELEM_WATER, TOD_ELEM_EARTH,
    TOD_ELEM_LIGHTNING, TOD_ELEM_DARK, TOD_ELEM_COUNT
} tod_element;

typedef enum tod_spell_id {
    TOD_SPELL_FIRE_BALL, TOD_SPELL_FIRE_BOLT, TOD_SPELL_FIRE_RING, TOD_SPELL_FIRE_WALL,
    TOD_SPELL_WATER_BALL, TOD_SPELL_WATER_FREEZE, TOD_SPELL_WATER_SHIELD,
    TOD_SPELL_EARTH_BALL, TOD_SPELL_EARTH_WALL, TOD_SPELL_EARTH_GUARDIAN,
    TOD_SPELL_LIGHTNING, TOD_SPELL_LIGHTNING_CHAIN,
    TOD_SPELL_HEAL, TOD_SPELL_KI_SHIELD, TOD_SPELL_REFLECTION, TOD_SPELL_TERROR,
    TOD_SPELL_FIRE_SPIRAL = 16, TOD_SPELL_WATER_WAVE, TOD_SPELL_EARTH_SPEAR,
    TOD_SPELL_LIGHTNING_WAVE, TOD_SPELL_LEECH_HEALTH, TOD_SPELL_LEECH_KI,
    TOD_SPELL_DOUBLE_SPEED, TOD_SPELL_BOOST_ARMOR, TOD_SPELL_COUNT = 24
} tod_spell_id;

typedef enum tod_spell_kind {
    TOD_SPELL_KIND_PROJ, TOD_SPELL_KIND_AOE, TOD_SPELL_KIND_CHAIN,
    TOD_SPELL_KIND_HEAL, TOD_SPELL_KIND_BUFF, TOD_SPELL_KIND_DEBUFF
} tod_spell_kind;

typedef struct tod_spell_def {
    tod_spell_id id;
    tod_element element;
    tod_spell_kind kind;
    char xml_name[32], display_name[32], desc[64], gfx_dir[96], sound_dir[96];
    int32_t mana_base, mana_incr, dmg_min_base, dmg_max_base, dmg_min_incr, dmg_max_incr;
    uint16_t radius_px, duration_ticks;
    int16_t knockback_px;
    uint8_t max_level[7], req_level[7];
} tod_spell_def;

typedef struct tod_spell_catalog {
    tod_spell_def defs[TOD_SPELL_COUNT];
} tod_spell_catalog;

typedef struct tod_status_effects {
    uint16_t poison_ticks;
    int32_t poison_dmg;
    uint16_t burn_ticks;
    int32_t burn_dmg;
    uint16_t freeze_ticks, shock_ticks, terror_ticks;
    uint16_t shield_ticks;
    int32_t shield_power;
    uint16_t reflect_ticks;
    uint8_t reflect_pct;
    uint16_t haste_ticks;
    int8_t resist[TOD_ELEM_COUNT];
    uint8_t burn_owner; /* Party slot credited for burn damage. */
    uint8_t poison_owner; /* Party slot credited for poison damage. */
} tod_status_effects;

void tod_spells_init_defaults(tod_spell_catalog *cat);
void tod_spells_load_vfs(tod_spell_catalog *cat, const tod_vfs *vfs);
int tod_spells_class_index(const char *hero_id);
int32_t tod_spells_mana_cost(const tod_spell_def *d, uint8_t level);
void tod_spells_init_hero(tod_game_hero *h);
bool tod_spells_can_upgrade(const tod_game *g, size_t hero_idx, tod_spell_id id);
bool tod_spells_upgrade(tod_game *g, size_t hero_idx, tod_spell_id id);
bool tod_spells_cast(tod_game *g, size_t hero_idx, tod_spell_id id,
                     int32_t target_x, int32_t target_y);
void tod_spells_tick_statuses(tod_game *g);
void tod_spells_apply_hit(tod_game *g, size_t owner_hero, tod_game_actor *target,
                          tod_element elem, int32_t raw_dmg, uint16_t burn_ticks,
                          uint16_t freeze_ticks, uint16_t shock_ticks,
                          int32_t knockback_px, uint8_t chains_left);
const char *tod_element_name(tod_element elem);

#endif
