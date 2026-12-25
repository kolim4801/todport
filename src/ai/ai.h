/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef TOD_AI_H
#define TOD_AI_H
#include "sim/game.h"
typedef enum { TOD_AI_ARCH_MELEE = 0, TOD_AI_ARCH_RANGED, TOD_AI_ARCH_CASTER, TOD_AI_ARCH_BOSS } tod_ai_archetype;
const char *tod_ai_component(void);
const char *tod_ai_stance_name(tod_ai_stance s);
const char *tod_ai_formation_name(tod_ai_formation f);
tod_ai_archetype tod_ai_classify_actor(const tod_game_actor *a);
void tod_ai_load_tactics_vfs(tod_game *g);
void tod_ai_formation_offset(tod_ai_formation form, size_t slot, uint8_t facing, int32_t *out_dx, int32_t *out_dy);
void tod_ai_tick(tod_game *g);
void tod_ai_attach(tod_game *g);
#endif
