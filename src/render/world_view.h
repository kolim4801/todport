/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef TOD_WORLD_VIEW_H
#define TOD_WORLD_VIEW_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "fmt/s8_anim.h"
#include "fmt/world.h"
#include "render/canvas.h"
#include "sim/game.h"
#include "vfs/vfs.h"

enum {
    TOD_WV_MAX_REX = 96,
    TOD_WV_MAX_REX_OPEN = 16,
    TOD_WV_REX_BUDGET_BYTES = (24u * 1024u * 1024u),
    TOD_WV_FRAME_CACHE_SLOTS = 512,
    TOD_WV_FRAME_HASH_CAP = 1024,
    TOD_WV_FRAME_BUDGET_BYTES = (24u * 1024u * 1024u),
    TOD_WV_MAX_CHAR_CACHE = 48
};

typedef struct { float x, y, vy; uint8_t r, g, b, life, max_life; char text[32]; } tod_wv_float_text;

typedef struct {
    char path[256];
    bool is_fur, open;
    tod_world_rex rex;
    size_t bytes;
    uint64_t last_use;
} tod_wv_rex_slot;

typedef struct {
    bool used;
    uint64_t key;
    tod_s8_image img;
    size_t bytes;
    uint64_t last_use;
} tod_wv_frame_slot;

typedef struct {
    bool used, loaded;
    char id[64];
    tod_char_anim_spec spec;
    tod_s8_palette pal;
    bool has_pal;
    tod_s8_palette clan_pals[3];
    uint8_t clan_pal_state[3];
    /* Indexed by tod_actor_anim. */
    tod_s8 *clips[5];
    uint8_t clip_armor[5];
    uint8_t clip_weapon[5];
    uint8_t clip_state[5];
    tod_s8_palette clip_pals[5];
    bool has_clip_pal[5];
    uint64_t last_use;
} tod_wv_char_entry;

typedef struct {
    bool loaded;
    tod_s8_image title_bg, title_logo;
    tod_s8_image hud_bg;
    tod_s8_image dark_hud_bg;
    tod_s8_image life_orb[4];
    tod_s8_image mana_orb[4];
    tod_s8_image dark_life_orb[4];
    tod_s8_image dark_mana_orb[4];
    tod_s8_image life_rings;
    tod_s8_image mana_rings;
    tod_s8_image play_btn;
    tod_s8_image spell_btn, spell_btns[TOD_SPELL_COUNT];
    tod_s8_image tactic_blank;
    tod_s8_image btn_daimyo[2];
    tod_s8_image btn_stats[2];
    tod_s8_image btn_inv[2];
    tod_s8_image btn_taskbar[2];
    tod_s8_image btn_switch_wpn[2];
    tod_s8_image task_frame;
    tod_s8_image task_icons[5];
    tod_s8_image mini_hp;
    tod_s8_image mini_ki;
    tod_s8_image hilite[4];
    tod_s8_image belt_jars[4];
    tod_s8_image pot_hp;
    tod_s8_image pot_ki;
    tod_s8_image heads[7][2];
    tod_s8_image enemy_bar_frame;
    tod_s8_image enemy_bar_fill;
    tod_s8_image cursor_game, cursor_attack, cursor_hammer, cursor_quest, cursor_tao, cursor_warlord;
    tod_s8_image cmd_rings[7], class_names[7];
    tod_s8_image inv_bg;
    tod_s8_image inv_hl;
    tod_s8_image stats_bg;
    tod_s8_image teleport_bg;
    tod_s8_image teleport_tabs[4];
    tod_s8_image teleport_icon_citadel;
    tod_s8_image dialog_big, shogun_frame;
    tod_s8_image dialog_med;
    tod_s8_image prv_nxt_frame;
    tod_s8_image btn_prev;
    tod_s8_image btn_next;
    tod_s8_image btn_blacksmith;
    tod_s8_image btn_priest;
    tod_s8_image btn_cancel_l;
    tod_s8_image btn_cancel_r;
    tod_s8_image btn_edit, inv_wpn_katana, inv_wpn_bow, inv_wpn_staff, inv_arm_cloth, loot_gold, loot_hp, loot_ki, loot_katana, loot_armor;
    tod_s8_image loot_bow, loot_helm, loot_component, loot_waystone, loot_uber, loot_antidote, loot_restorative;
    tod_s8_image btn_quest_notify[2], automap_team[2];
} tod_wv_ui_art;

typedef enum {
    TOD_WV_HUD_NONE = 0,
    TOD_WV_HUD_BG,
    TOD_WV_HUD_HERO_0,
    TOD_WV_HUD_HERO_1,
    TOD_WV_HUD_HERO_2,
    TOD_WV_HUD_HERO_3,
    TOD_WV_HUD_DAIMYO,
    TOD_WV_HUD_STATS,
    TOD_WV_HUD_INV,
    TOD_WV_HUD_TASKBAR,
    TOD_WV_HUD_SWITCH_WPN,
    TOD_WV_HUD_BELT_HP,
    TOD_WV_HUD_BELT_KI,
    TOD_WV_HUD_TASK_CHAT,
    TOD_WV_HUD_TASK_TACTICS,
    TOD_WV_HUD_TASK_SPELL,
    TOD_WV_HUD_TASK_MAP,
    TOD_WV_HUD_TASK_QUEST
} tod_wv_hud_action;

typedef enum {
    TOD_WV_MOD_NONE = 0,
    TOD_WV_MOD_BG,
    TOD_WV_MOD_CLOSE,
    TOD_WV_MOD_PREV_HERO,
    TOD_WV_MOD_NEXT_HERO,
    TOD_WV_MOD_OPEN_CUBE,
    TOD_WV_MOD_OPEN_STASH,
    TOD_WV_MOD_PORTAL_TAB,
    TOD_WV_MOD_ROW,
    TOD_WV_MOD_OPT_DEC,
    TOD_WV_MOD_OPT_INC,
    TOD_WV_MOD_OPT_SAVE,
    TOD_WV_MOD_OPT_LOAD,
    TOD_WV_MOD_OPT_RESUME,
    TOD_WV_MOD_OPT_QUIT
} tod_wv_modal_hit;

enum { TOD_WV_SAVE_SLOTS = 5 };
enum {
    TOD_OPT_DISPLAY = 0, TOD_OPT_FULLSCREEN, TOD_OPT_VSYNC,
    TOD_OPT_MASTER, TOD_OPT_MUSIC, TOD_OPT_SFX, TOD_OPT_MUTE, TOD_OPT_REVERB, TOD_OPT_PROMPTS, TOD_OPT_AUTOLOOT,
    TOD_OPT_SLOT_BASE = 10, TOD_OPT_RESUME = 15, TOD_OPT_QUIT = 16,
    TOD_OPT_ROW_COUNT = 17
};

typedef enum {
    TOD_PROMPTS_AUTO = 0, TOD_PROMPTS_ON = 1, TOD_PROMPTS_OFF = 2
} tod_prompts_mode;

typedef struct {
    bool occupied;
    char summary[48];
} tod_wv_save_slot_info;

typedef struct {
    int display_mode;
    bool fullscreen;
    bool vsync;
    int master_vol;
    int music_vol;
    int sfx_vol;
    bool muted;
    int reverb_mode;
    tod_prompts_mode prompts_mode;
    bool auto_loot;
    bool hardcore_locked;
    tod_wv_save_slot_info slots[TOD_WV_SAVE_SLOTS];
} tod_wv_options_state;

typedef struct {
    uint8_t connected_pads;
    int8_t seat_owner[4]; /* Seat 0 is MKB. Other seats store a pad index or -1. */
} tod_wv_prompt_state;

enum { TOD_WV_MAX_PARTICLES = 512, TOD_WV_MAX_CUTAWAY = 64 };
typedef struct {
    float x, y, vx, vy;
    uint8_t r, g, b, life, max_life, size;
} tod_wv_particle;

typedef struct {
    const tod_vfs *vfs;
    tod_font font;
    tod_font ui_font;
    tod_font compact_font;
    bool has_ui_font;
    tod_wv_ui_art ui;
    char synced_level[64];
    tod_wv_rex_slot rexes[TOD_WV_MAX_REX];
    size_t rex_count;
    size_t rex_bytes;
    /* Both indices use UINT16_MAX for unresolved resources. */
    uint16_t lex_res_rex[TOD_WORLD_MAX_LEX_RES];
    uint16_t lex_res_entry[TOD_WORLD_MAX_LEX_RES];
    tod_wv_frame_slot frames[TOD_WV_FRAME_CACHE_SLOTS];
    int16_t frame_hash[TOD_WV_FRAME_HASH_CAP];
    void *light_pool;
    tod_canvas bg_cache;
    bool bg_valid;
    int32_t bg_cam_x, bg_cam_y;
    uint32_t bg_transitions;
    uint64_t bg_sprite_hash;
    uint64_t bg_emlt_opened[8];
    bool bg_static_valid, bg_static_has_dynamic;
    uint64_t bg_static_hash;
    uint8_t *bg_dynamic_ns;
    size_t bg_dynamic_capacity;
    void *sprite_bounds;
    size_t sprite_bounds_capacity;
    uint64_t bg_static_raw_hash;
    void *draw_queue;
    uint64_t *topo_adj;
    uint16_t *topo_indeg;
    uint16_t *topo_order;
    uint8_t *topo_done;
    void *topo_out;
    size_t topo_capacity;
    size_t frame_bytes;
    tod_wv_char_entry chars[TOD_WV_MAX_CHAR_CACHE];
    uint64_t use_seq;
    bool show_title;
    uint8_t title_view;
    char *credits_text;
    size_t credits_lines;
    float credits_scroll;
    int8_t title_cursor;
    uint8_t selected_diff;
    char movie_paths[20][96];
    size_t movie_count;
    bool playing_movie;
    char movie_title[64];
    uint32_t movie_frame, movie_total_frames, movie_w, movie_h;
    const uint8_t *movie_rgba;
    bool show_help, show_inv, show_portals, show_stash, show_cube, show_codex;
    uint8_t show_service;
    int8_t service_cursor;
    bool show_stats, show_taskbar, show_map;
    bool show_options, show_spells, show_quests;
    bool show_tactics;
    int8_t tactics_cursor;
    int8_t spell_cursor;
    int8_t options_cursor;
    tod_wv_options_state opt_state;
    tod_wv_prompt_state prompt_state;
    uint8_t portal_page;
    int32_t mouse_x, mouse_y;
    bool alt_held;
    int8_t inv_target_hero;
    int8_t inv_cursor, stash_cursor;
    size_t last_msg_head;
    uint64_t last_msg_tick;
    tod_world_map automap;
    bool has_automap;
    uint8_t automap_opacity;
    tod_wv_particle particles[TOD_WV_MAX_PARTICLES];
    tod_wv_float_text ftext[24];
    int32_t prev_hero_hp[TOD_GAME_PARTY], prev_hero_lvl[TOD_GAME_PARTY], prev_actor_hp[TOD_GAME_MAX_ACTORS];
    bool ftext_primed;
    uint32_t ftext_transitions;
    uint64_t ftext_last_tick;
    uint32_t vfx_rng;
    uint64_t vfx_last_tick;
    uint32_t vfx_last_transitions;
    bool fx_disabled;
    bool classic_mode;
    uint32_t cutaway_id[TOD_WV_MAX_CUTAWAY];
    uint8_t cutaway_alpha[TOD_WV_MAX_CUTAWAY], cutaway_seen[TOD_WV_MAX_CUTAWAY];
    uint8_t cutaway_hold[TOD_WV_MAX_CUTAWAY];
    uint64_t cutaway_last_tick;
    bool cutaway_tick_valid;
    size_t cutaway_count;
    float smooth_cam_x, smooth_cam_y;
    bool smooth_cam_valid;
    int32_t view_cam_x, view_cam_y;
    bool view_cam_valid;
    uint64_t smooth_cam_ns;
    uint32_t smooth_cam_transitions;
    int32_t smooth_cam_w, smooth_cam_h;
    uint64_t transition_fade_ns;
    uint32_t transition_fade_last;
    bool transition_fade_primed;
    float smooth_hp_frac, smooth_ki_frac;
    bool orb_smooth_valid;
    uint8_t orb_smooth_hero;
    uint64_t orb_smooth_ns;
    uint16_t *light_grid;
    size_t light_grid_cap;
    float interp_alpha;
    bool interp_valid;
    uint32_t interp_transitions;
    int32_t prev_cam_x, prev_cam_y;
    int64_t prev_hero_x[TOD_GAME_PARTY], prev_hero_y[TOD_GAME_PARTY];
    uint64_t prev_hero_tag[TOD_GAME_PARTY];
    int64_t prev_actor_x[TOD_GAME_MAX_ACTORS], prev_actor_y[TOD_GAME_MAX_ACTORS];
    size_t prev_actor_count;
    uint8_t prev_actor_active[TOD_GAME_MAX_ACTORS];
    uint64_t prev_actor_tag[TOD_GAME_MAX_ACTORS];
    int64_t prev_proj_x[TOD_GAME_MAX_PROJ], prev_proj_y[TOD_GAME_MAX_PROJ];
    uint8_t prev_proj_active[TOD_GAME_MAX_PROJ];
    uint32_t prev_proj_ttl[TOD_GAME_MAX_PROJ];
    uint64_t prev_proj_tag[TOD_GAME_MAX_PROJ];
} tod_world_view;

int tod_world_view_title_hit(const tod_world_view *wv, int32_t cw, int32_t ch, int32_t mx, int32_t my);
void tod_world_view_open_credits(tod_world_view *wv);
void tod_world_view_float_tick(tod_world_view *wv, const tod_game *g);
int tod_world_view_init(tod_world_view *wv, const tod_vfs *vfs);
void tod_world_view_shutdown(tod_world_view *wv);
void tod_world_view_capture_prev(tod_world_view *wv, const tod_game *g);
void tod_world_view_set_interp(tod_world_view *wv, float alpha);
void tod_world_view_set_classic(tod_world_view *wv, bool classic);
void tod_world_view_render(tod_world_view *wv, tod_canvas *canvas, const tod_game *g);
size_t tod_world_view_cache_bytes(const tod_world_view *wv);
int tod_world_view_hud_hit_hero(const tod_game *g, int32_t canvas_w,
                               int32_t canvas_h, int32_t mx, int32_t my);
tod_wv_hud_action tod_world_view_hud_hit(const tod_world_view *wv, const tod_game *g,
                                         int32_t canvas_w, int32_t canvas_h,
                                         int32_t mx, int32_t my);
bool tod_world_view_orig_modal_ready(const tod_world_view *wv, int32_t canvas_w, int32_t canvas_h);
tod_wv_modal_hit tod_world_view_modal_hit(const tod_world_view *wv, const tod_game *g,
                                          int32_t canvas_w, int32_t canvas_h,
                                          int32_t mx, int32_t my, int *out_row);

#endif
