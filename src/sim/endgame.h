/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef TOD_SIM_ENDGAME_H
#define TOD_SIM_ENDGAME_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "core/core.h"
#include "fmt/world.h"
#include "platform/platform.h"
#include "sim/mod_overlay.h"

enum {
    TOD_ENDGAME_STASH_MAX = 32,
    TOD_ENDGAME_CODEX_MAX = 24,
    TOD_ENDGAME_FALLEN_MAX = 64,
    TOD_ENDGAME_INV_MAX = 24,
    TOD_ENDGAME_ENTRANCES_MAX = 8,
    TOD_ENDGAME_PROPS_MAX = 24,
    TOD_ENDGAME_PROFILE_MAX_BYTES = 1024 * 1024,
    TOD_ENDGAME_SAVE_PATH_CAP = 256,
    TOD_ENDGAME_DMG_POPUPS = 16,
    TOD_ENDGAME_TERROR_PERIOD_TICKS = 3600
};

typedef enum tod_item_rarity {
    TOD_RARITY_NORMAL = 0,
    TOD_RARITY_MAGIC,
    TOD_RARITY_RARE,
    TOD_RARITY_UNIQUE,
    TOD_RARITY_WAYSTONE,
    TOD_RARITY_UBER_FRAGMENT,
    TOD_RARITY_COMPONENT
} tod_item_rarity;

typedef enum tod_affix_mask {
    TOD_AFFIX_FAST = 1u << 0,
    TOD_AFFIX_EXTRA_STRONG = 1u << 1,
    TOD_AFFIX_IRON_SKIN = 1u << 2,
    TOD_AFFIX_FIRE_ENCHANTED = 1u << 3,
    TOD_AFFIX_FROST_NOVA = 1u << 4,
    TOD_AFFIX_CURSED = 1u << 5,
    TOD_AFFIX_VAMPIRIC = 1u << 6,
    TOD_AFFIX_BOSS_GUARDIAN = 1u << 7
} tod_affix_mask;

typedef enum tod_entrance_kind {
    TOD_ENTRANCE_CAVE = 0,
    TOD_ENTRANCE_PORTAL,
    TOD_ENTRANCE_HOUSE,
    TOD_ENTRANCE_SHRINE,
    TOD_ENTRANCE_DEEP_STAIRS,
    TOD_ENTRANCE_RETURN,
    TOD_ENTRANCE_UBER
} tod_entrance_kind;

typedef enum tod_endgame_prop_kind {
    TOD_PROP_CHEST = 0,
    TOD_PROP_HEAL_SHRINE,
    TOD_PROP_FRENZY_SHRINE,
    TOD_PROP_CUBE_ALTAR
} tod_endgame_prop_kind;

typedef enum tod_cube_recipe {
    TOD_CUBE_UPGRADE_COMPONENTS = 0,
    TOD_CUBE_REFORGE_GEAR = 1,
    TOD_CUBE_CRAFT_WAYSTONE = 2,
    TOD_CUBE_OPEN_UBER = 3
} tod_cube_recipe;

typedef struct tod_endgame_item_record {
    bool occupied;
    uint8_t kind;
    tod_item_rarity rarity;
    int32_t bonus_dmg, bonus_arm, potency, value;
    uint32_t waystone_depth;
    uint8_t codex_id; /* UINT8_MAX means no Codex entry. */
    char name[48];
    char affix_tag[32];
} tod_endgame_item_record;

typedef struct tod_endgame_clan_seq {
    uint64_t clan_id;
    uint64_t clan_nonce;
    uint64_t vault_seq;
} tod_endgame_clan_seq;

typedef struct tod_endgame_vault_tx {
    bool active;
    uint8_t is_deposit, stash_slot, inv_slot;
    uint64_t clan_id, from_seq, to_seq;
    tod_endgame_item_record item;
} tod_endgame_vault_tx;

typedef struct tod_endgame_entrance {
    bool active;
    tod_entrance_kind kind;
    int32_t x, y;
    char label[48];
    char dest_level[64];
    char dest_point[64];
    uint32_t target_depth;
    uint64_t seed;
} tod_endgame_entrance;

typedef struct tod_endgame_prop {
    bool active, used;
    tod_endgame_prop_kind kind;
    int32_t x, y;
    char label[32];
} tod_endgame_prop;

typedef struct tod_endgame_dmg_popup {
    bool active;
    int32_t x, y, value;
    uint16_t ttl;
    bool is_crit, is_heal;
} tod_endgame_dmg_popup;

typedef struct tod_endgame_codex_def {
    uint8_t id, kind;
    tod_item_rarity rarity;
    int32_t bonus_dmg, bonus_arm;
    const char *name;
    const char *affix_tag;
} tod_endgame_codex_def;

typedef struct tod_endgame_clan_tx {
    bool active;
    uint64_t clan_id;
    uint64_t clan_nonce;
    uint32_t prev_codex;
    char save_path[TOD_ENDGAME_SAVE_PATH_CAP];
} tod_endgame_clan_tx;

typedef struct tod_endgame_profile {
    bool hardcore;
    uint64_t profile_id;
    uint64_t generation, revision, next_clan_id;
    uint64_t stash_seq;
    uint32_t codex_discovered;
    uint32_t living_hardcore_clans;
    tod_endgame_item_record stash[TOD_ENDGAME_STASH_MAX];
    uint32_t fallen_count;
    uint64_t fallen_clans[TOD_ENDGAME_FALLEN_MAX];
    uint32_t clan_seq_count, clan_seq_cap;
    tod_endgame_clan_seq *clan_seqs;
    tod_endgame_vault_tx pending_tx;
    tod_endgame_clan_tx pending_clan;
} tod_endgame_profile;

/* Initialize fresh storage. Shut down an owned profile before reinitializing it. */
void tod_endgame_profile_init(tod_endgame_profile *prof, bool hardcore);
void tod_endgame_profile_shutdown(tod_endgame_profile *prof);
/* Replace a zeroed or initialized destination with an independent copy. */
int tod_endgame_profile_clone(tod_endgame_profile *dst, const tod_endgame_profile *src);
/* The caller frees the encoded buffer. Failed codec calls leave outputs intact. */
int tod_endgame_profile_encode(const tod_endgame_profile *prof, uint8_t **out_buf,
                               size_t *out_len);
/* The destination must be zeroed or initialized. */
int tod_endgame_profile_decode(tod_endgame_profile *prof, bool expected_hardcore,
                               const uint8_t *buf, size_t len);
/* Use fresh output storage. Keep the partition lock through all commits, then release it. */
int tod_endgame_profile_open_and_load(const char *dir, bool hardcore,
                                      tod_endgame_profile *out,
                                      tod_platform_lock **out_lock);
int tod_endgame_profile_commit(const char *dir, bool hardcore,
                               tod_endgame_profile *prof);
int tod_endgame_profile_alloc_clan_id(tod_endgame_profile *prof, uint64_t *out_id);
uint64_t tod_endgame_profile_clan_nonce(const tod_endgame_profile *prof, uint64_t clan_id);
void tod_endgame_profile_release_clan_id(tod_endgame_profile *prof, uint64_t clan_id);
int tod_endgame_profile_restore_clan(tod_endgame_profile *prof, uint64_t clan_id,
                                     uint64_t clan_nonce);
bool tod_endgame_profile_is_fallen(const tod_endgame_profile *prof,
                                  uint64_t clan_id);
int tod_endgame_profile_record_fallen(tod_endgame_profile *prof, uint64_t clan_id);
int tod_endgame_profile_reserve_living_clan(tod_endgame_profile *prof);
uint64_t tod_endgame_profile_clan_vault_seq(const tod_endgame_profile *prof, uint64_t clan_id);
int tod_endgame_profile_begin_vault_tx(tod_endgame_profile *prof, uint64_t clan_id,
                                       bool is_deposit, uint8_t stash_slot, uint8_t inv_slot,
                                       const tod_endgame_item_record *item,
                                       uint64_t *out_new_seq);
int tod_endgame_profile_abort_vault_tx(tod_endgame_profile *prof);
void tod_endgame_profile_finish_vault_tx(tod_endgame_profile *prof);
bool tod_endgame_profile_can_load(const tod_endgame_profile *prof, uint64_t save_profile_id,
                                  uint64_t clan_id, uint64_t save_clan_nonce,
                                  uint64_t save_vault_seq);
int tod_endgame_profile_reconcile_load(tod_endgame_profile *prof, uint64_t save_profile_id,
                                       uint64_t clan_id, uint64_t save_clan_nonce,
                                       uint64_t save_vault_seq, bool *out_profile_changed);

const char *tod_rarity_name(tod_item_rarity r);
int32_t tod_endgame_scale_stat(int32_t base, uint32_t depth, tod_difficulty diff,
                               bool is_hp);
uint32_t tod_endgame_roll_affixes(tod_rng *rng, uint32_t depth, bool force_boss,
                                 char *out_tag, size_t tag_cap);
void tod_endgame_pick_floor_level(const tod_world_ini *ini, tod_rng *rng,
                                  tod_entrance_kind kind, uint32_t depth,
                                  char out_level[64]);
void tod_endgame_terror_zone_name(const tod_world_ini *ini, uint32_t zone_idx,
                                  char *out_name, size_t cap);
size_t tod_endgame_codex_count(void);
const tod_endgame_codex_def *tod_endgame_codex_get(uint8_t id);
bool tod_endgame_codex_record(tod_endgame_profile *prof, uint8_t id);
int tod_endgame_cube_transmute(tod_endgame_item_record *items, size_t count,
                               tod_cube_recipe recipe, tod_rng *rng,
                               uint32_t depth, bool *out_uber_ready,
                               char *out_msg, size_t msg_cap);

#endif
