#ifndef TOD_SIM_GAME_H
#define TOD_SIM_GAME_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "core/core.h"
#include "fmt/s8_anim.h"
#include "fmt/world.h"
#include "sim/endgame.h"
#include "sim/quests.h"
#include "sim/sim.h"
#include "sim/spells.h"
#include "sim/services.h"
#include "vfs/vfs.h"

enum {
    TOD_GAME_PARTY = 4,
    TOD_GAME_MAX_ACTORS = 96,
    TOD_GAME_MAX_PROJ = 32,
    TOD_GAME_MAX_LOOT = 64,
    TOD_GAME_INV_MAX = 24,
    TOD_GAME_MAX_GATES = 16,
    TOD_GAME_MAX_PATH = 64,
    TOD_GAME_MAX_MSGS = 6,
    TOD_GAME_MAX_VISITED = 64,
    TOD_GAME_AUDIO_MAX = 32,
    TOD_GAME_SAVE_MAX_BYTES = 2304 * 1024
};

typedef enum tod_actor_anim {
    TOD_ANIM_NEUTRAL = 0,
    TOD_ANIM_RUN,
    TOD_ANIM_ATTACK,
    TOD_ANIM_HIT,
    TOD_ANIM_DEATH
} tod_actor_anim;

typedef enum {
    TOD_AUD_EV_ATTACK = 1,
    TOD_AUD_EV_HIT,
    TOD_AUD_EV_DEATH,
    TOD_AUD_EV_PICKUP,
    TOD_AUD_EV_EQUIP,
    TOD_AUD_EV_POTION,
    TOD_AUD_EV_DOOR,
    TOD_AUD_EV_PORTAL,
    TOD_AUD_EV_LEVEL_UP,
    TOD_AUD_EV_CUBE,
    TOD_AUD_EV_SPELL
} tod_game_audio_kind;

typedef struct {
    tod_game_audio_kind kind;
    char actor_id[64];
    uint8_t armor_tier;
    uint8_t weapon_slot;
    uint8_t spell_id, element;
    int32_t world_x;
    int32_t world_y;
} tod_game_audio_ev;

typedef enum tod_loot_kind {
    TOD_LOOT_GOLD = 0,
    TOD_LOOT_HP_POTION,
    TOD_LOOT_KI_POTION,
    TOD_LOOT_SWORD,
    TOD_LOOT_BOW,
    TOD_LOOT_ARMOR,
    TOD_LOOT_COMPONENT = 6,
    TOD_LOOT_WAYSTONE = 7,
    TOD_LOOT_UBER_FRAGMENT = 8,
    TOD_LOOT_ANTIDOTE = 9, TOD_LOOT_RESTORATIVE = 10
} tod_loot_kind;

typedef enum { TOD_SLOT_WEAPON = 0, TOD_SLOT_HEAD, TOD_SLOT_BODY, TOD_SLOT_ARMS,
               TOD_SLOT_LEGS, TOD_SLOT_AMULET, TOD_EQUIP_SLOT_COUNT } tod_equip_slot;
typedef enum { TOD_STAT_NONE = 0, TOD_STAT_STR = 1, TOD_STAT_DEX = 2,
               TOD_STAT_VIT = 3, TOD_STAT_CHA = 4, TOD_STAT_KI = 5 } tod_stat_kind;

typedef struct tod_game_waypoint {
    int32_t x, y;
} tod_game_waypoint;

typedef struct tod_game_hero {
    char id[32];
    char display_name[32];
    int64_t x, y; /* 16.16 fixed-point world pixels */
    int32_t target_x, target_y;
    bool has_move_target;
    tod_game_waypoint path[TOD_GAME_MAX_PATH];
    uint8_t path_len, path_idx;
    uint8_t facing; /* 0..7, as returned by tod_anim_dir8_from_screen_delta */
    tod_actor_anim anim;
    uint16_t anim_tick;
    uint16_t attack_cd;
    uint16_t hit_stun;
    int32_t hp, max_hp, ki, max_ki;
    int32_t str, dex, vit, level, xp, next_xp;
    int32_t charisma, str_max, dex_max, vit_max, cha_max, ki_max_cap;
    uint16_t stat_points;
    uint8_t wear_atk_ctr, wear_def_ctr;
    int32_t gear_dmg_applied, gear_arm_applied;
    int32_t base_weapon_min, base_weapon_max, base_armor_def;
    int32_t weapon_min, weapon_max, armor_def, speed_px, range_px;
    tod_weapon_class weapon_class;
    tod_weapon_class base_weapon_class;
    uint8_t armor_tier;
    uint8_t weapon_slot;
    bool is_ranged;
    bool alive;
    int32_t target_actor;
    uint16_t attack_hit_frame;
    bool attack_did_hit;
    uint8_t spell_lvl[TOD_SPELL_COUNT], selected_spell, spell_points;
    uint16_t spell_cd;
    tod_status_effects status;
} tod_game_hero;

typedef enum { TOD_STANCE_AGGRESSIVE = 0, TOD_STANCE_NEUTRAL, TOD_STANCE_DEFENSIVE, TOD_STANCE_HOLD, TOD_STANCE_COUNT } tod_ai_stance;
typedef enum { TOD_FORM_WEDGE = 0, TOD_FORM_LINE, TOD_FORM_BOX, TOD_FORM_SPREAD, TOD_FORM_COUNT } tod_ai_formation;
typedef struct { int32_t max_follow_px, max_enemy_px; uint8_t injured_hp_pct, min_mana_pct; } tod_tactic_params;
typedef struct { tod_ai_stance stance; tod_ai_formation formation; tod_tactic_params params[TOD_STANCE_COUNT]; bool tactics_loaded; } tod_ai_state;

typedef struct tod_game_actor {
    bool active, alive, hostile;
    char id[64];
    char display_name[64];
    int64_t x, y, spawn_x, spawn_y; /* 16.16 fixed-point world pixels */
    uint8_t facing;
    tod_actor_anim anim;
    uint16_t anim_tick;
    uint16_t attack_cd;
    uint16_t hit_stun;
    int32_t hp, max_hp, dmg_min, dmg_max, speed_px, range_px;
    uint16_t attack_hit_frame;
    bool attack_did_hit;
    uint32_t xp_reward;
    uint32_t affix_mask;
    uint8_t elite_tier, boss_phase;
    char affix_label[48];
    tod_status_effects status;
    uint16_t spell_cd;
} tod_game_actor;

typedef struct tod_game_proj {
    bool active, from_party;
    int64_t x, y, vx, vy; /* 16.16 fixed-point */
    int32_t damage;
    uint16_t ttl;
    uint8_t owner_hero;
    uint8_t element, spell_id;
    uint16_t aoe_radius, burn_ticks, freeze_ticks, shock_ticks;
    int16_t knockback_px;
    uint8_t chains_left;
} tod_game_proj;

typedef struct tod_game_loot {
    bool active;
    tod_loot_kind kind;
    int32_t x, y;
    int32_t amount;
    int32_t value;
    int32_t bonus_dmg, bonus_arm;
    uint8_t equip_slot;
    int16_t req_str, req_dex, req_level;
    char name[48];
    tod_item_rarity rarity;
    uint32_t waystone_depth;
    uint8_t codex_id;
    char affix_tag[32];
} tod_game_loot;

typedef struct tod_game_item {
    bool occupied;
    tod_loot_kind kind;
    char name[48];
    int32_t bonus_dmg, bonus_arm, potency, value;
    uint8_t equip_slot;
    int16_t req_str, req_dex, req_level;
    int8_t equipped_by; /* -1 in bag, 0..6 if equipped */
    uint16_t durability, max_durability;
    tod_item_rarity rarity;
    uint32_t waystone_depth;
    uint8_t codex_id;
    char affix_tag[32];
} tod_game_item;

typedef struct tod_game_gate {
    char label[32];
    char level_name[64];
    char point_name[64];
} tod_game_gate;

enum { TOD_AUTOLOOT_LEGACY = 0, TOD_AUTOLOOT_OFF = 1, TOD_AUTOLOOT_CONSUMABLES = 2 };

typedef struct tod_game_cmd {
    bool dismiss_dialogue;
    int8_t move_dx, move_dy; /* -1..1 */
    bool click_world;
    int32_t click_world_x, click_world_y;
    bool click_secondary;
    int8_t select_hero; /* -1 or 0..3 */
    bool attack_pressed, interact_pressed, pickup_pressed;
    uint8_t auto_loot_mode;
    bool use_hp_potion, use_ki_potion;
    bool use_antidote, use_restorative;
    int8_t equip_inv_idx; /* -1 or 0..23 */
    uint8_t equip_target; /* 0 = auto living owner, 1..4 = party hero 0..3 */
    int8_t teleport_gate_idx; /* -1 or 0..15 */
    int8_t seat_move_dx[TOD_GAME_PARTY], seat_move_dy[TOD_GAME_PARTY];
    bool seat_attack[TOD_GAME_PARTY];
    bool pad_target_valid[TOD_GAME_PARTY];
    int32_t pad_target[TOD_GAME_PARTY];
    int8_t cube_recipe; /* 0 = none, 1..4 = tod_cube_recipe + 1 */
    int8_t stash_transfer_idx, inv_to_stash_idx; /* 0 = none, 1..max = slot + 1 */
    bool reset_world_pressed, toggle_loot_highlight;
    bool cast_spell;
    uint8_t cast_spell_id; /* 0 = selected_spell, 1..TOD_SPELL_COUNT = spell ID + 1 */
    int32_t cast_target_x, cast_target_y;
    uint8_t service_op, service_arg0, service_arg1;
    uint8_t set_stance, set_formation;
    uint8_t upgrade_spell_id, select_spell_id; /* 0 = none, 1..TOD_SPELL_COUNT = spell ID + 1 */
    uint8_t spend_stat, spend_stat_hero;
    uint32_t cam_request, cam_accept;
} tod_game_cmd;

#define TOD_GAME_CMD_IDLE { \
    .select_hero = -1, .equip_inv_idx = -1, .teleport_gate_idx = -1 \
}

typedef struct tod_game_level_state {
    bool used;
    char level_name[64];
    size_t actor_count;
    tod_game_actor actors[TOD_GAME_MAX_ACTORS];
    tod_game_loot loot[TOD_GAME_MAX_LOOT];
    bool has_endgame_features;
    tod_endgame_entrance entrances[TOD_ENDGAME_ENTRANCES_MAX];
    size_t entrance_count;
    tod_endgame_prop props[TOD_ENDGAME_PROPS_MAX];
    size_t prop_count;
    uint64_t emlt_opened[8];
} tod_game_level_state;

typedef struct tod_game {
    tod_quest_state quests;
    tod_ai_state ai;
    void (*ai_hook)(struct tod_game *g);
    uint64_t tick;
    tod_rng rng;
    int32_t canvas_w, canvas_h;
    const tod_vfs *vfs;
    bool has_vfs;
    tod_world_ini world_ini;
    bool has_ini;
    tod_world_lex lex;
    tod_world_stripped stripped;
    tod_world_walk walk;
    bool level_loaded, has_walk;
    char level_name[64];
    char display_name[64];
    char clan_name[32];
    int64_t cam_x, cam_y; /* world pixels */
    tod_coop_state coop;
    tod_game_hero party[TOD_GAME_PARTY];
    tod_game_hero reserves[TOD_GAME_RESERVES];
    uint8_t active_hero;
    tod_game_actor actors[TOD_GAME_MAX_ACTORS];
    size_t actor_count;
    int32_t selected_actor;
    tod_game_proj projs[TOD_GAME_MAX_PROJ];
    tod_game_loot loot[TOD_GAME_MAX_LOOT];
    /* Owned by tod_game, lazily allocated, freed by tod_game_shutdown,
       and persisted in saves. */
    tod_game_level_state *visited;
    size_t visited_count;
    tod_game_item inv[TOD_GAME_INV_MAX];
    tod_game_gate gates[TOD_GAME_MAX_GATES];
    size_t gate_count;
    int32_t gold, health_potions, ki_potions;
    int32_t antidote_potions, restorative_potions;
    uint32_t kills, transitions;
    char messages[TOD_GAME_MAX_MSGS][96];
    size_t msg_head;
    uint8_t coop_players; /* 0 is treated as 1 */
    bool endgame_enabled, hardcore_enabled, hardcore_dead, hardcore_ledger_error;
    bool in_procedural_dungeon, uber_portal_open, loot_highlight;
    tod_difficulty difficulty;
    uint64_t world_seed, clan_id, vault_seq;
    uint64_t profile_id;
    uint64_t clan_nonce;
    uint32_t dungeon_depth, mastery_rank, terror_zone_idx, terror_ticks;
    uint32_t mastery_xp; /* Progress toward the next rank. */
    char return_level[64], return_point[64];
    tod_rng endgame_rng;
    tod_endgame_entrance entrances[TOD_ENDGAME_ENTRANCES_MAX];
    size_t entrance_count;
    tod_endgame_prop props[TOD_ENDGAME_PROPS_MAX];
    size_t prop_count;
    tod_endgame_dmg_popup popups[TOD_ENDGAME_DMG_POPUPS];
    tod_endgame_profile *profile; /* Borrowed, NULL in Base Parity. */
    bool profile_needs_commit;
    uint64_t emlt_opened[8];
    /* Transient FIFO. Readers drain it with tod_game_clear_audio_events(). */
    tod_game_audio_ev audio_events[TOD_GAME_AUDIO_MAX];
    uint8_t audio_event_count;
    tod_spell_catalog spells;
} tod_game;

void tod_game_clear_audio_events(tod_game *g);

void tod_game_init_synthetic(tod_game *g, uint64_t seed,
                             int32_t canvas_w, int32_t canvas_h);

/* Returns 0 on success or -1 on failure. Failure cleans up and zeroes *g. */
int tod_game_init_vfs(tod_game *g, const tod_vfs *vfs, const char *start_level,
                      uint64_t seed, int32_t canvas_w, int32_t canvas_h);

void tod_game_shutdown(tod_game *g);
void tod_game_enable_endgame(tod_game *g, tod_difficulty diff, bool hardcore,
                             uint64_t world_seed, uint32_t start_depth,
                             tod_endgame_profile *profile, uint64_t clan_id);
void tod_game_set_coop_players(tod_game *g, uint8_t players);
void tod_game_reset_world(tod_game *g);
int tod_game_activate_waystone(tod_game *g, int inv_idx);
void tod_game_item_to_record(const tod_game_item *in, tod_endgame_item_record *out);
void tod_game_item_from_record(const tod_endgame_item_record *in, tod_game_item *out);

/* Returns 0 on success or -1 on failure. */
int tod_game_change_level(tod_game *g, const char *level_name,
                          const char *point_name);

void tod_game_tick(tod_game *g, const tod_game_cmd *cmd);
bool tod_game_spend_stat_point(tod_game *g, size_t hero_idx, tod_stat_kind stat);
void tod_game_recompute_hero_gear(tod_game *g, size_t roster_idx);
const char *tod_equip_slot_name(uint8_t slot);
void tod_game_damage_actor_elem(tod_game *g, size_t hero_idx, size_t actor_idx,
                                int32_t dmg, tod_element elem);

/* Shared fixed-point geometry and combat hooks for the simulation. */
uint32_t tod_game_dist_px(int64_t x1, int64_t y1, int64_t x2, int64_t y2);
bool tod_game_step_pos(const tod_game *g, int64_t *x, int64_t *y, int64_t dx, int64_t dy);
bool tod_game_segment_open(const tod_game *g, int64_t x1, int64_t y1, int64_t x2, int64_t y2);
void tod_game_knockback_actor(const tod_game *g, tod_game_actor *a,
                              int64_t source_x, int64_t source_y, int32_t distance);
void tod_game_spell_audio(tod_game *g, const tod_game_hero *h, const tod_spell_def *d);
int32_t tod_game_resist_damage(const tod_status_effects *status, tod_element elem, int32_t dmg);
void tod_game_damage_hero_elem(tod_game *g, tod_game_hero *h, int32_t dmg, tod_element elem);
bool tod_game_world_blocked(const tod_game *g, int32_t px, int32_t py);
int tod_game_find_path(const tod_game *g, int32_t sx, int32_t sy,
                       int32_t tx, int32_t ty, tod_game_waypoint *out_pts,
                       size_t max_pts, size_t *out_len);
uint64_t tod_game_digest(const tod_game *g);
int tod_game_save_encode(const tod_game *g, uint8_t **out_buf, size_t *out_len);
int tod_game_save_peek_summary(const uint8_t *buf, size_t len, char *level_out, size_t level_cap,
                               int *hero_level_out, uint64_t *gold_out);
int tod_game_save_peek_identity(const uint8_t *buf, size_t len, bool *out_endgame,
                                uint64_t *out_profile_id, uint64_t *out_clan_id,
                                uint64_t *out_clan_nonce);

/* If *g has a VFS, reloads the saved level from it while restoring the exact
 * saved coordinates, party, actors, loot, inventory, RNG state, and tick. */
int tod_game_save_decode(tod_game *g, const uint8_t *buf, size_t len);

void tod_game_push_msg(tod_game *g, const char *msg);
void tod_game_set_canvas_size(tod_game *g, int32_t canvas_w, int32_t canvas_h);

#endif /* TOD_SIM_GAME_H */
