/* SPDX-License-Identifier: GPL-3.0-or-later */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "sim/game.h"

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "%s:%d: %s\n", __func__, __LINE__, #x); return 1; } } while (0)
enum { FP = 65536 };
static const tod_game_cmd idle = { .select_hero = -1, .equip_inv_idx = -1, .teleport_gate_idx = -1 };

static void ready(tod_game *g, tod_spell_id id)
{
    g->party[0].spell_lvl[id] = 1;
    g->party[0].spell_cd = 0;
    g->party[0].ki = 10000;
}

static void enemies(tod_game *g, int count)
{
    g->actor_count = (size_t)count;
    for (int i = 0; i < count; ++i) {
        g->actors[i] = (tod_game_actor){ .active = true, .alive = true, .hostile = true,
            .x = g->party[0].x + (int64_t)(40 + i * 40) * FP, .y = g->party[0].y,
            .hp = 1000, .max_hp = 1000, .speed_px = 2, .range_px = 10,
            .dmg_min = 20, .dmg_max = 20 };
    }
}

static int test_spells(tod_game *g)
{
    static const char *const classes[] = {
        "Leader", "Archer", "Brick", "Ninja", "Wizard", "Swordsman", "Berserker"
    };
    tod_spell_catalog defaults;
    tod_spells_init_defaults(&defaults);
    for (size_t cls = 0; cls < sizeof classes / sizeof classes[0]; ++cls) {
        tod_game_hero hero = {0};
        strcpy(hero.id, classes[cls]);
        tod_spells_init_hero(&hero);
        for (size_t id = 0; id < TOD_SPELL_COUNT; ++id) {
            if (hero.spell_lvl[id]) {
                CHECK(defaults.defs[id].max_level[cls] >= 5);
                CHECK(defaults.defs[id].req_level[cls] <= 1);
            }
        }
    }
    tod_game_hero *h = &g->party[0];
    const tod_spell_def *fire = &g->spells.defs[TOD_SPELL_FIRE_BALL];
    CHECK(fire->element == TOD_ELEM_FIRE && fire->kind == TOD_SPELL_KIND_PROJ);
    CHECK(tod_spells_mana_cost(fire, 1) == fire->mana_base);
    CHECK(tod_spells_mana_cost(fire, 3) == fire->mana_base + 2 * fire->mana_incr);
    CHECK(!tod_spells_can_upgrade(NULL, 0, TOD_SPELL_HEAL));
    strcpy(h->id, "Wizard"); h->level = 99; h->spell_points = 2; h->spell_lvl[TOD_SPELL_FIRE_BALL] = 1;
    CHECK(tod_spells_upgrade(g, 0, TOD_SPELL_FIRE_BALL));
    CHECK(h->spell_points == 1 && h->spell_lvl[TOD_SPELL_FIRE_BALL] == 2);
    h->spell_lvl[TOD_SPELL_FIRE_BALL] = fire->max_level[4];
    CHECK(!tod_spells_upgrade(g, 0, TOD_SPELL_FIRE_BALL));
    enemies(g, 1); ready(g, TOD_SPELL_FIRE_BALL);
    CHECK(tod_spells_cast(g, 0, TOD_SPELL_FIRE_BALL, (int32_t)(g->actors[0].x / FP), (int32_t)(h->y / FP)));
    CHECK(g->projs[0].active && g->projs[0].element == TOD_ELEM_FIRE && g->projs[0].burn_ticks == 60);
    for (int i = 0; i < 10 && g->projs[0].active; ++i) tod_game_tick(g, &idle);
    CHECK(g->actors[0].hp < 1000 && g->actors[0].status.burn_ticks > 0);
    int hp = g->actors[0].hp;
    for (int i = 0; i < 15; ++i) tod_spells_tick_statuses(g);
    CHECK(g->actors[0].hp < hp);
    enemies(g, 1); ready(g, TOD_SPELL_LIGHTNING);
    CHECK(tod_spells_cast(g, 0, TOD_SPELL_LIGHTNING, (int32_t)(g->actors[0].x / FP), (int32_t)(h->y / FP)));
    CHECK(g->projs[0].active && g->projs[0].shock_ticks == 60);
    for (int i = 0; i < 10 && g->projs[0].active; ++i) tod_game_tick(g, &idle);
    CHECK(g->actors[0].status.shock_ticks > 0);
    enemies(g, 1); ready(g, TOD_SPELL_WATER_FREEZE);
    int32_t ki = h->ki;
    CHECK(!tod_spells_cast(g, 0, TOD_SPELL_WATER_FREEZE, (int32_t)(h->x / FP + 361), (int32_t)(h->y / FP)));
    CHECK(h->ki == ki && h->spell_cd == 0);
    CHECK(tod_spells_cast(g, 0, TOD_SPELL_WATER_FREEZE, (int32_t)(g->actors[0].x / FP), (int32_t)(h->y / FP)));
    int64_t x = g->actors[0].x;
    tod_game_tick(g, &idle);
    CHECK(g->actors[0].status.freeze_ticks && g->actors[0].x == x);
    enemies(g, 3); ready(g, TOD_SPELL_LIGHTNING_CHAIN);
    for (size_t i = 0; i < g->actor_count; ++i) g->actors[i].x = h->x + 400 * FP;
    ki = h->ki;
    CHECK(!tod_spells_cast(g, 0, TOD_SPELL_LIGHTNING_CHAIN, (int32_t)(g->actors[0].x / FP), (int32_t)(h->y / FP)));
    CHECK(h->ki == ki && h->spell_cd == 0);
    enemies(g, 3);
    CHECK(tod_spells_cast(g, 0, TOD_SPELL_LIGHTNING_CHAIN, (int32_t)(g->actors[0].x / FP), (int32_t)(h->y / FP)));
    CHECK(g->actors[0].hp < 1000 && g->actors[1].hp < 1000 && g->actors[2].hp < 1000);
    for (unsigned lvl = 254; lvl <= 255; ++lvl) {
        enemies(g, 3); ready(g, TOD_SPELL_LIGHTNING_CHAIN);
        h->spell_lvl[TOD_SPELL_LIGHTNING_CHAIN] = (uint8_t)lvl;
        CHECK(tod_spells_cast(g, 0, TOD_SPELL_LIGHTNING_CHAIN, (int32_t)(g->actors[0].x / FP), (int32_t)(h->y / FP)));
        CHECK(g->actors[1].hp < 1000 && g->actors[2].hp < 1000);
    }
    h->hp = h->max_hp - 20; h->status.burn_ticks = 30; ready(g, TOD_SPELL_HEAL);
    CHECK(tod_spells_cast(g, 0, TOD_SPELL_HEAL, 0, 0));
    CHECK(h->hp > h->max_hp - 20 && !h->status.burn_ticks);
    ready(g, TOD_SPELL_KI_SHIELD); CHECK(tod_spells_cast(g, 0, TOD_SPELL_KI_SHIELD, 0, 0));
    hp = h->hp; tod_game_damage_hero_elem(g, h, 5, TOD_ELEM_PHYSICAL); CHECK(h->hp == hp);
    ready(g, TOD_SPELL_REFLECTION); CHECK(tod_spells_cast(g, 0, TOD_SPELL_REFLECTION, 0, 0));
    enemies(g, 1); g->actors[0].x = h->x + 5 * FP; g->actors[0].range_px = 40;
    for (int i = 0; i < 5 && g->actors[0].hp == 1000; ++i) tod_game_tick(g, &idle);
    CHECK(g->actors[0].hp < 1000);
    enemies(g, 1); ready(g, TOD_SPELL_TERROR);
    CHECK(tod_spells_cast(g, 0, TOD_SPELL_TERROR, 0, 0));
    x = g->actors[0].x; tod_game_tick(g, &idle); CHECK(g->actors[0].x > x);
    return 0;
}

static int test_save(tod_game *g, tod_game *loaded)
{
    uint8_t *buf = NULL; size_t len = 0;
    tod_game_init_synthetic(g, 42, 640, 480);
    g->party[0].spell_lvl[TOD_SPELL_HEAL] = 3;
    g->party[0].spell_points = 4; g->party[0].selected_spell = TOD_SPELL_HEAL;
    g->party[0].status.freeze_ticks = 42; g->actors[0].status.burn_ticks = 31;
    g->actors[0].status.burn_dmg = 2; g->actors[0].status.burn_owner = 0;
    CHECK(tod_game_save_encode(g, &buf, &len) == 0);
    memset(&loaded->spells, 0, sizeof loaded->spells);
    int rc = tod_game_save_decode(loaded, buf, len); free(buf);
    CHECK(rc == 0);
    CHECK(memcmp(&loaded->spells, &g->spells, sizeof g->spells) == 0);
    CHECK(loaded->party[0].spell_lvl[TOD_SPELL_HEAL] == 3 && loaded->party[0].spell_points == 4);
    CHECK(loaded->party[0].selected_spell == TOD_SPELL_HEAL && loaded->party[0].status.freeze_ticks == 42);
    CHECK(loaded->actors[0].status.burn_ticks == 31 && loaded->actors[0].status.burn_dmg == 2);
    return 0;
}

int main(void)
{
    tod_game *g = calloc(1, sizeof *g), *loaded = calloc(1, sizeof *loaded);
    if (!g || !loaded) { free(g); free(loaded); return 1; }
    tod_game_init_synthetic(g, 42, 640, 480);
    tod_game_init_synthetic(loaded, 42, 640, 480);
    int rc = test_spells(g) || test_save(g, loaded);
    tod_game_shutdown(g); tod_game_shutdown(loaded); free(g); free(loaded);
    return rc;
}
