/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef TOD_WORLD_H
#define TOD_WORLD_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "s8.h"
#include "vfs/vfs.h"

enum {
    TOD_WORLD_MAX_INI_BYTES = 262144,
    TOD_WORLD_MAX_LEVELS = 128,
    TOD_WORLD_MAX_STRIPPED_BYTES = 65536,
    TOD_WORLD_MAX_POINTS = 256,
    TOD_WORLD_MAX_WALK_BYTES = 4 * 1024 * 1024,
    TOD_WORLD_MAX_WALK_DIM = 4096,
    TOD_WORLD_MAX_WALK_CELLS = 16777216,
    TOD_WORLD_MAX_MAP_BYTES = 1024 * 1024,
    TOD_WORLD_MAX_MAP_COLS = 20,
    TOD_WORLD_MAX_MAP_ROWS = 20,
    TOD_WORLD_MAP_TILE = 200,
    TOD_WORLD_MAX_REX_BYTES = 32 * 1024 * 1024,
    TOD_WORLD_MAX_REX_ENTRIES = 4096,
    TOD_WORLD_MAX_LEX_BYTES = 16 * 1024 * 1024,
    TOD_WORLD_MAX_LEX_DEPTH = 16,
    TOD_WORLD_MAX_LEX_RES = 4096,
    TOD_WORLD_MAX_LEX_SPRITES = 16384,
    TOD_WORLD_MAX_LEX_SPAWNS = 1024,
    TOD_WORLD_MAX_LEX_PORTALS = 256,
    TOD_WORLD_MAX_LEX_OCOLS = 16384,
    TOD_WORLD_MAX_LEX_LIGHTS = 1024,
    TOD_WORLD_MAX_LEX_LINKS = 16384,
    TOD_WORLD_MAX_LEX_KV = 64,
    TOD_WORLD_MAX_LEX_CHILDREN = 4096,
    TOD_WORLD_MAX_LEX_OCOLS_PER_OBJECT = 1024,
    TOD_WORLD_MAX_LEX_VERTS = 1024,
    TOD_WORLD_MAX_LEX_CELLS = 65536,
    TOD_WORLD_MAX_LEX_SORT_GROUPS = 32768,
    TOD_WORLD_MAX_LEX_SORT_VERTS = 131072,
    TOD_WORLD_MAX_TEXT = 63,
    TOD_WORLD_MAX_REX_NAME = 127
};

typedef enum tod_world_status {
    TOD_WORLD_OK = 0,
    TOD_WORLD_ERR_ARGUMENT,
    TOD_WORLD_ERR_FORMAT,
    TOD_WORLD_ERR_LIMIT,
    TOD_WORLD_ERR_NOMEM,
    TOD_WORLD_ERR_IO
} tod_world_status;

typedef enum tod_world_res_kind {
    TOD_WORLD_RES_RGRA,
    TOD_WORLD_RES_RANI,
    TOD_WORLD_RES_RPLT,
    TOD_WORLD_RES_RSND
} tod_world_res_kind;

typedef struct tod_world_level_info {
    char *level_name;
    char *level_dir;
    char *lex_prefix;
    char *fur_prefix;
    char *music_path;
    uint8_t ambient_light;
    uint8_t env_type;
    char display_name[TOD_WORLD_MAX_TEXT + 1];
} tod_world_level_info;

typedef struct tod_world_ini {
    size_t level_count;
    tod_world_level_info *levels;
} tod_world_ini;

typedef struct tod_world_point {
    char name[TOD_WORLD_MAX_TEXT + 1];
    int32_t world_x;
    int32_t world_y;
} tod_world_point;

typedef struct tod_world_stripped {
    uint32_t version;
    uint32_t point_count;
    tod_world_point *points;
    int32_t px_bbox[4]; /* min_x, min_y, max_x, max_y */
    int32_t uv_bbox[4]; /* min_u, max_u, min_v, max_v */
    uint32_t stats[4];
} tod_world_stripped;

typedef struct tod_world_walk {
    uint32_t version;
    uint32_t width;
    uint32_t height;
    size_t row_stride; /* Rounded size of one row in bytes. */
    size_t grid_bytes;
    uint8_t *grid; /* Continuous bitstream, including across rows. */
} tod_world_walk;

typedef struct tod_world_rex_entry {
    tod_world_res_kind kind;
    char name[TOD_WORLD_MAX_REX_NAME + 1];
    uint32_t meta[4]; /* Quad RGRA only: x_off, y_off, w, h. */
    uint32_t payload_hdr_offset;
    uint32_t payload_size;
    const uint8_t *payload;
} tod_world_rex_entry;

typedef struct tod_world_rex {
    bool is_quad_rex;
    uint32_t entry_count;
    tod_world_rex_entry *entries;
    uint8_t *owned_data; /* NULL for an in-memory open. */
} tod_world_rex;

typedef struct tod_world_lex_res {
    tod_world_res_kind kind;
    char name[256];
    uint32_t w;
    uint32_t h;
    uint32_t frames;
} tod_world_lex_res;

typedef struct tod_world_lex_sprite {
    int32_t x;
    int32_t y;
    uint16_t flags;
    uint32_t res_idx;
    uint32_t pal_idx; /* EGRA, raw wire value. */
    uint32_t speed_bits; /* EANI */
    uint32_t pal_or_mode; /* EANI */
    uint32_t extra; /* EANI */
    bool alt_state;
    bool is_anim;
    bool loop_anim;
    bool in_sortable;
    int32_t sort_y;
    int32_t sort_group;
    int32_t emlt_id;
    uint8_t emlt_state;
} tod_world_lex_sprite;

typedef struct tod_world_lex_light {
    int32_t x;
    int32_t y;
    uint32_t radius;
    uint32_t rgba;
    bool alt_state;
} tod_world_lex_light;

typedef struct tod_world_lex_link {
    uint32_t res_idx;
    uint32_t pal_idx;
} tod_world_lex_link;

typedef struct tod_world_lex_cell {
    int16_t u;
    int16_t v;
    uint16_t link_idx;
} tod_world_lex_cell;

typedef struct tod_world_lex_spawn {
    int32_t x;
    int32_t y;
    uint8_t flags;
    char char_or_group_id[TOD_WORLD_MAX_TEXT + 1];
    bool alt_state;
} tod_world_lex_spawn;

typedef struct tod_world_lex_portal {
    int32_t x;
    int32_t y;
    char script[64];
    char name[64];
    char dest_level[64];
    char dest_point[64];
    char portal_name[64];
    bool alt_state;
} tod_world_lex_portal;

typedef struct tod_world_lex_vertex {
    int32_t x;
    int32_t y;
} tod_world_lex_vertex;

typedef struct tod_world_lex_sort_group {
    uint32_t vert_offset;
    uint16_t vert_count;
    uint8_t sort_mode;
} tod_world_lex_sort_group;

typedef struct tod_world_lex_ocol {
    uint32_t vertex_count;
    tod_world_lex_vertex *vertices;
    uint32_t flags;
    bool alt_state;
    int32_t emlt_id;
    uint8_t emlt_state;
    int32_t min_x, min_y, max_x, max_y;
} tod_world_lex_ocol;

typedef struct tod_world_lex {
    int32_t ref_w;
    int32_t ref_h;
    uint32_t rev;
    uint32_t res_count;
    tod_world_lex_res *resources;
    size_t sprite_count;
    tod_world_lex_sprite *sprites;
    size_t spawn_count;
    tod_world_lex_spawn *spawns;
    size_t portal_count;
    tod_world_lex_portal *portals;
    size_t ocol_count;
    tod_world_lex_ocol *ocols;
    size_t light_count;
    tod_world_lex_light *lights;
    size_t link_count;
    tod_world_lex_link *links;
    int32_t grid_bounds[4];
    uint32_t grid_cell_count;
    tod_world_lex_cell *grid_cells;
    size_t sort_group_count;
    tod_world_lex_sort_group *sort_groups;
    size_t sort_vert_count;
    tod_world_lex_vertex *sort_verts;
    size_t emlt_count;
} tod_world_lex;

/* Errors leave all output structs and pointers unmodified. Release allocated
 * outputs with their corresponding *_free function before reuse. */
tod_world_status tod_world_ini_open(const void *data, size_t len,
                                   tod_world_ini *out);
tod_world_status tod_world_ini_load_vfs(const tod_vfs *vfs, const char *vfs_path,
                                       tod_world_ini *out);
void tod_world_ini_free(tod_world_ini *ini);
const tod_world_level_info *tod_world_ini_find(const tod_world_ini *ini,
                                              const char *level_name);

tod_world_status tod_world_stripped_open(const void *data, size_t len,
                                        tod_world_stripped *out);
tod_world_status tod_world_stripped_load_vfs(const tod_vfs *vfs, const char *vfs_path,
                                            tod_world_stripped *out);
void tod_world_stripped_free(tod_world_stripped *stripped);
const tod_world_point *tod_world_stripped_find(const tod_world_stripped *stripped,
                                              const char *name);

tod_world_status tod_world_walk_open(const void *data, size_t len,
                                    tod_world_walk *out);
tod_world_status tod_world_walk_load_vfs(const tod_vfs *vfs, const char *vfs_path,
                                       tod_world_walk *out);
void tod_world_walk_free(tod_world_walk *walk);
void tod_world_walk_world_to_cell(const tod_world_walk *walk,
                                const tod_world_stripped *stripped,
                                int32_t px, int32_t py, int32_t *out_gx, int32_t *out_gy);
bool tod_world_walk_blocked(const tod_world_walk *walk, int32_t gx, int32_t gy);
bool tod_world_walk_world_blocked(const tod_world_walk *walk,
                                   const tod_world_stripped *stripped,
                                   int32_t px, int32_t py);

/* Keep the input bytes alive until tod_world_rex_free. The VFS form owns them. */
tod_world_status tod_world_rex_open(const void *data, size_t len,
                                   bool is_quad_rex, tod_world_rex *out);
tod_world_status tod_world_rex_load_vfs(const tod_vfs *vfs, const char *vfs_path,
                                       bool is_quad_rex, tod_world_rex *out);
void tod_world_rex_free(tod_world_rex *rex);
const tod_world_rex_entry *tod_world_rex_find(const tod_world_rex *rex,
                                            const char *name);

/* Release the independent S8 output with tod_s8_free. */
tod_world_status tod_world_rex_open_s8(const tod_world_rex_entry *entry,
                                      tod_s8 **out_s8);
tod_world_status tod_world_rex_get_palette(const tod_world_rex_entry *entry,
                                          tod_s8_palette *out_pal);

tod_world_status tod_world_lex_open(const void *data, size_t len,
                                   tod_world_lex *out);
tod_world_status tod_world_lex_load_vfs(const tod_vfs *vfs, const char *vfs_path,
                                       tod_world_lex *out);
void tod_world_lex_free(tod_world_lex *lex);
int32_t tod_world_lex_eval_sort_y(const tod_world_lex *lex, int32_t sort_group,
                                  int32_t world_x, int32_t fallback_y);
bool tod_world_lex_emlt_blocked(const tod_world_lex *lex, const uint64_t *opened_bits,
                                size_t opened_words, int32_t px, int32_t py,
                                int32_t *out_emlt_id);

typedef struct tod_world_map {
    int32_t tile_origin_x, tile_origin_y;
    uint32_t width, height;
    uint8_t *rgba;
    size_t rgba_size;
} tod_world_map;

tod_world_status tod_world_map_open(const void *data, size_t len,
                                   tod_world_map *out);
tod_world_status tod_world_map_load_vfs(const tod_vfs *vfs, const char *vfs_path,
                                       tod_world_map *out);
void tod_world_map_free(tod_world_map *map);

#endif /* TOD_WORLD_H */
