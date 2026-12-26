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
    CHECK(TOD_SPELL_COUNT == 24);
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
    h->hp = h->max_hp; h->status.poison_ticks = 60; h->status.poison_dmg = 20;
    h->status.resist[TOD_ELEM_WATER] = 50;
    g->actors[0].status = (tod_status_effects){.poison_ticks = 60, .poison_dmg = 20};
    hp = g->actors[0].hp;
    tod_spells_tick_statuses(g);
    CHECK(h->hp == h->max_hp - 10 && g->actors[0].hp == hp - 20);
    for (int i = 0; i < 59; ++i) tod_spells_tick_statuses(g);
    CHECK(!h->status.poison_ticks && !h->status.poison_dmg);
    CHECK(!g->actors[0].status.poison_ticks && !g->actors[0].status.poison_dmg);
    enemies(g, 1);
    g->actors[0].hp = 1; g->actors[0].xp_reward = 7;
    g->actors[0].status = (tod_status_effects){.poison_ticks = 30, .poison_dmg = 20, .poison_owner = 1};
    int32_t xp = g->party[1].xp;
    tod_spells_tick_statuses(g);
    CHECK(!g->actors[0].alive && g->party[1].xp == xp + 7);
    h->status.resist[TOD_ELEM_WATER] = 0;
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
    const tod_spell_id aoe[] = {TOD_SPELL_WATER_WAVE, TOD_SPELL_FIRE_SPIRAL, TOD_SPELL_LIGHTNING_WAVE};
    for (size_t i = 0; i < sizeof aoe / sizeof aoe[0]; ++i) {
        enemies(g, 1); ready(g, aoe[i]);
        CHECK(tod_spells_cast(g, 0, aoe[i], (int32_t)(g->actors[0].x / FP), (int32_t)(h->y / FP)));
        tod_status_effects *s = &g->actors[0].status;
        CHECK((i == 0 ? s->freeze_ticks : i == 1 ? s->burn_ticks : s->shock_ticks) ==
              g->spells.defs[aoe[i]].duration_ticks);
    }
    const tod_spell_id leech[] = {TOD_SPELL_LEECH_HEALTH, TOD_SPELL_LEECH_KI};
    for (size_t i = 0; i < sizeof leech / sizeof leech[0]; ++i) {
        enemies(g, 1); ready(g, leech[i]);
        h->hp = h->max_hp / 2;
        CHECK(tod_spells_cast(g, 0, leech[i], (int32_t)(g->actors[0].x / FP), (int32_t)(h->y / FP)));
        if (i == 1) h->ki = 0;
        int32_t before = i == 0 ? h->hp : h->ki;
        for (int tick = 0; tick < 10 && g->actors[0].hp == 1000; ++tick) tod_game_tick(g, &idle);
        CHECK(g->actors[0].hp < 1000 && (i == 0 ? h->hp : h->ki) > before);
    }
    ready(g, TOD_SPELL_DOUBLE_SPEED); CHECK(tod_spells_cast(g, 0, TOD_SPELL_DOUBLE_SPEED, 0, 0));
    CHECK(h->status.haste_ticks == g->spells.defs[TOD_SPELL_DOUBLE_SPEED].duration_ticks);
    ready(g, TOD_SPELL_BOOST_ARMOR); CHECK(tod_spells_cast(g, 0, TOD_SPELL_BOOST_ARMOR, 0, 0));
    CHECK(h->status.shield_ticks == g->spells.defs[TOD_SPELL_BOOST_ARMOR].duration_ticks);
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
    g->actors[0].status.poison_ticks = 30; g->actors[0].status.poison_dmg = 5;
    g->actors[0].status.poison_owner = 2;
    CHECK(tod_game_save_encode(g, &buf, &len) == 0);
    memset(&loaded->spells, 0, sizeof loaded->spells);
    int rc = tod_game_save_decode(loaded, buf, len); free(buf);
    CHECK(rc == 0);
    CHECK(memcmp(&loaded->spells, &g->spells, sizeof g->spells) == 0);
    CHECK(loaded->party[0].spell_lvl[TOD_SPELL_HEAL] == 3 && loaded->party[0].spell_points == 4);
    CHECK(loaded->party[0].selected_spell == TOD_SPELL_HEAL && loaded->party[0].status.freeze_ticks == 42);
    CHECK(loaded->actors[0].status.burn_ticks == 31 && loaded->actors[0].status.burn_dmg == 2);
    CHECK(loaded->actors[0].status.poison_ticks == 30 && loaded->actors[0].status.poison_dmg == 5 && loaded->actors[0].status.poison_owner == 2);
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
