/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef TOD_S8_ANIM_H
#define TOD_S8_ANIM_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "vfs/vfs.h"
#include "fmt/s8.h"
#include "fmt/xml_bin.h"

#define TOD_CHAR_ANIM_MAX_SLOTS 24u
#define TOD_CHAR_ANIM_NAME_MAX 32u
#define TOD_CHAR_ANIM_DIR_MAX 64u
#define TOD_CHAR_ANIM_PATH_MAX 128u
#define TOD_S8_ANIM_MAX_DIRS 16u
#define TOD_S8_ANIM_MAX_DELAY_MILLI 3600000u

typedef enum tod_s8_anim_status {
    TOD_S8_ANIM_OK = 0,
    TOD_S8_ANIM_ERR_ARG,
    TOD_S8_ANIM_ERR_FORMAT,
    TOD_S8_ANIM_ERR_LIMIT,
    TOD_S8_ANIM_ERR_NOT_FOUND,
    TOD_S8_ANIM_ERR_VFS,
    TOD_S8_ANIM_ERR_S8
} tod_s8_anim_status;

typedef enum tod_anim_dir8 {
    TOD_DIR8_S = 0,
    TOD_DIR8_SW = 1,
    TOD_DIR8_W = 2,
    TOD_DIR8_NW = 3,
    TOD_DIR8_N = 4,
    TOD_DIR8_NE = 5,
    TOD_DIR8_E = 6,
    TOD_DIR8_SE = 7
} tod_anim_dir8;

typedef enum tod_weapon_class {
    TOD_WEAPON_SWORD = 0,
    TOD_WEAPON_DUAL_SWORD,
    TOD_WEAPON_POLEARM,
    TOD_WEAPON_THROWING,
    TOD_WEAPON_BOW,
    TOD_WEAPON_UNARMED
} tod_weapon_class;

typedef struct tod_char_anim_slot {
    char type[TOD_CHAR_ANIM_NAME_MAX];
    char anim_dir[TOD_CHAR_ANIM_DIR_MAX];
    char palette[TOD_CHAR_ANIM_PATH_MAX];
    char sound[TOD_CHAR_ANIM_PATH_MAX];
    uint8_t dirs;
    bool shadow;
    uint32_t delay_milli;
} tod_char_anim_slot;

typedef struct tod_char_anim_spec {
    char name[TOD_CHAR_ANIM_DIR_MAX];
    char directory[TOD_CHAR_ANIM_DIR_MAX];
    char palette[TOD_CHAR_ANIM_PATH_MAX];
    bool is_samurai;
    uint8_t directions;
    uint16_t melee_attack_frame;
    uint16_t ranged_attack_frame;
    uint16_t spell_cast_frame;
    tod_char_anim_slot slots[TOD_CHAR_ANIM_MAX_SLOTS];
    size_t slot_count;
} tod_char_anim_spec;

/* Output parameters are left unmodified on error. */
const char *tod_s8_anim_status_str(tod_s8_anim_status status);
uint8_t tod_anim_dir8_from_screen_delta(int64_t dx, int64_t dy, uint8_t fallback_dir);
uint8_t tod_anim_dir16_from_screen_delta(int64_t dx, int64_t dy, uint8_t fallback_dir);
void tod_anim_world_draw_pos(int32_t anchor_x, int32_t anchor_y,
                            const tod_s8_image *img, int32_t *out_x, int32_t *out_y);
bool tod_anim_samurai_weapon_slot(const char *directory, tod_weapon_class weapon,
                                 uint8_t *out_slot);
tod_s8_anim_status tod_s8_anim_clip_layout(uint16_t total_frames, uint8_t effective_dirs,
                                         uint16_t *out_frames_per_dir);
tod_s8_anim_status tod_s8_anim_frame_index(uint16_t total_frames, uint8_t effective_dirs,
                                         uint8_t dir_or_variant, uint16_t step,
                                         uint16_t *out_frame_index);
tod_s8_anim_status tod_char_anim_from_xml(const tod_xml_doc *doc,
                                        tod_char_anim_spec *out_spec);
tod_s8_anim_status tod_char_anim_load_vfs(const tod_vfs *vfs, const char *xml_bin_path,
                                         tod_char_anim_spec *out_spec);
const tod_char_anim_slot *tod_char_anim_find_slot(const tod_char_anim_spec *spec,
                                                const char *action_type);
uint8_t tod_char_anim_slot_dirs(const tod_char_anim_spec *spec, const tod_char_anim_slot *slot);
tod_s8_anim_status tod_char_anim_resolve_s8_vfs(const tod_vfs *vfs,
                                               const tod_char_anim_spec *spec,
                                               const char *action_type, uint8_t armor_tier,
                                               uint8_t weapon_slot, char *out_path, size_t out_cap);
tod_s8_anim_status tod_char_anim_resolve_palette_vfs(const tod_vfs *vfs,
                                                    const char *palette_ref,
                                                    tod_s8_palette *out_pal);

#endif /* TOD_S8_ANIM_H */
