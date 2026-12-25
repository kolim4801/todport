/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "sim/game.h"
#include "sim/services.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #x); result = 1; goto cleanup; } } while (0)

static void equip(tod_game *g, int index)
{
    tod_game_cmd cmd = {.select_hero = -1, .equip_inv_idx = index,
                        .teleport_gate_idx = -1, .equip_target = 1};
    tod_game_tick(g, &cmd);
}

int main(void)
{
    int result = 0;
    tod_game *g = calloc(1, sizeof *g), *loaded = calloc(1, sizeof *loaded);
    uint8_t *buf = NULL;
    size_t len = 0;
    CHECK(g && loaded);
    tod_game_init_synthetic(g, 42, 640, 480);
    tod_game_init_synthetic(loaded, 43, 640, 480);
    g->actor_count = 0;
    memset(g->inv, 0, sizeof g->inv);
    tod_game_hero *h = &g->party[0];
    int32_t base_arm = h->armor_def, base_min = h->weapon_min;
    for (int i = 0; i < TOD_EQUIP_SLOT_COUNT; ++i) {
        g->inv[i] = (tod_game_item){.occupied = true,
            .kind = i == 0 ? TOD_LOOT_SWORD : TOD_LOOT_ARMOR,
            .equip_slot = (uint8_t)i, .equipped_by = -1,
            .bonus_dmg = i == 0 ? 10 : 0, .bonus_arm = i,
            .durability = 100, .max_durability = 100, .codex_id = UINT8_MAX,
            .req_str = 1, .req_dex = 2, .req_level = 1};
        equip(g, i);
    }
    for (int i = 0; i < TOD_EQUIP_SLOT_COUNT; ++i) CHECK(g->inv[i].equipped_by == 0);
    CHECK(h->armor_def == base_arm + 15 && h->weapon_min == base_min + 10);
    g->inv[6] = (tod_game_item){.occupied = true, .kind = TOD_LOOT_ARMOR,
        .equip_slot = TOD_SLOT_HEAD, .equipped_by = -1, .bonus_arm = 7, .codex_id = UINT8_MAX};
    equip(g, 6);
    CHECK(g->inv[1].equipped_by == -1 && g->inv[6].equipped_by == 0);
    CHECK(g->inv[0].equipped_by == 0 && g->inv[2].equipped_by == 0);
    CHECK(h->armor_def == base_arm + 21);
    g->inv[7] = (tod_game_item){.occupied = true, .kind = TOD_LOOT_ARMOR,
        .equip_slot = TOD_SLOT_HEAD, .equipped_by = -1, .req_str = h->str + 1, .codex_id = UINT8_MAX};
    equip(g, 7);
    CHECK(g->inv[7].equipped_by == -1 && g->inv[6].equipped_by == 0);
    g->inv[8] = (tod_game_item){.occupied = true, .kind = TOD_LOOT_ARMOR,
        .equip_slot = TOD_SLOT_WEAPON, .equipped_by = -1, .durability = 100, .max_durability = 100};
    equip(g, 8);
    CHECK(g->inv[8].equip_slot == TOD_SLOT_BODY && g->inv[8].equipped_by == 0);
    g->inv[8].equip_slot = TOD_SLOT_WEAPON; /* Legacy save with an unnormalized slot. */
    h->wear_def_ctr = 9;
    tod_game_damage_hero_elem(g, h, 1, TOD_ELEM_PHYSICAL);
    CHECK(g->inv[8].durability == 99);
    g->inv[8].equipped_by = -1;
    equip(g, 2);

    h->stat_points = 10;
    int32_t hp = h->hp, ki = h->ki, max_hp = h->max_hp, max_ki = h->max_ki;
    for (int stat = TOD_STAT_STR; stat <= TOD_STAT_KI; ++stat)
        CHECK(tod_game_spend_stat_point(g, 0, (tod_stat_kind)stat));
    CHECK(h->max_hp == max_hp + 8 && h->hp == hp + 8);
    CHECK(h->max_ki == max_ki + 6 && h->ki == ki + 6);
    h->str_max = h->str; h->dex_max = h->dex; h->vit_max = h->vit;
    h->cha_max = h->charisma; h->ki_max_cap = h->max_ki;
    for (int stat = TOD_STAT_STR; stat <= TOD_STAT_KI; ++stat)
        CHECK(!tod_game_spend_stat_point(g, 0, (tod_stat_kind)stat));
    CHECK(h->stat_points == 5);
    h->str_max = h->str + 1; h->ki_max_cap = h->max_ki + 2;
    int32_t prev_level = h->level;
    g->actor_count = 1;
    g->actors[0].active = true; g->actors[0].alive = true;
    g->actors[0].hp = 1; g->actors[0].xp_reward = h->next_xp;
    tod_game_damage_actor_elem(g, 0, 0, 1, TOD_ELEM_PHYSICAL);
    CHECK(h->level > prev_level);
    CHECK(h->str == h->str_max && h->max_ki == h->ki_max_cap && h->ki == h->max_ki);

    int32_t full_min = h->weapon_min;
    g->inv[0].durability = 0;
    tod_game_recompute_hero_gear(g, 0);
    int32_t broken_min = h->weapon_min;
    CHECK(broken_min == full_min - 5);
    g->gold = 10000;
    CHECK(tod_services_exec(g, TOD_SVC_SMITH_REPAIR_ALL, 0, 0));
    CHECK(g->inv[0].durability == 100 && h->weapon_min == broken_min + 5);

    g->inv[0].bonus_dmg = -1000000;
    tod_game_recompute_hero_gear(g, 0);
    int32_t saved_base = h->base_weapon_min;
    CHECK(h->weapon_min == 0);
    g->inv[0].equipped_by = -1;
    tod_game_recompute_hero_gear(g, 0);
    CHECK(h->weapon_min == saved_base);
    g->inv[0].equipped_by = 0;
    g->inv[0].bonus_dmg = 10;
    tod_game_recompute_hero_gear(g, 0);
    CHECK(tod_game_save_encode(g, &buf, &len) == 0);
    CHECK(len > 8 && buf[8] == 12);
    CHECK(tod_game_save_decode(loaded, buf, len) == 0);
    for (int i = 0; i < TOD_EQUIP_SLOT_COUNT; ++i) {
        int index = i == TOD_SLOT_HEAD ? 6 : i;
        CHECK(loaded->inv[index].equipped_by == 0);
        CHECK(loaded->inv[index].equip_slot == g->inv[index].equip_slot);
        CHECK(loaded->inv[index].req_str == g->inv[index].req_str);
        CHECK(loaded->inv[index].req_dex == g->inv[index].req_dex);
        CHECK(loaded->inv[index].req_level == g->inv[index].req_level);
    }
    CHECK(loaded->party[0].base_weapon_min == h->base_weapon_min);
    CHECK(loaded->party[0].base_weapon_max == h->base_weapon_max);
    CHECK(loaded->party[0].base_armor_def == h->base_armor_def);
    CHECK(loaded->party[0].stat_points == h->stat_points);
    CHECK(loaded->party[0].charisma == h->charisma);
    CHECK(loaded->inv[7].req_str == g->inv[7].req_str);
    tod_game_cmd transfer = {.select_hero = -1, .equip_inv_idx = 0, .teleport_gate_idx = -1, .equip_target = 2};
    tod_game_tick(g, &transfer);
    CHECK(g->inv[0].equipped_by == 1 && h->weapon_min == h->base_weapon_min && g->party[1].weapon_min == g->party[1].base_weapon_min + 10);
    g->inv[0].kind = TOD_LOOT_BOW;
    tod_game_recompute_hero_gear(g, 1);
    CHECK(g->party[1].weapon_class == TOD_WEAPON_BOW && g->party[1].is_ranged);
    transfer.equip_target = 3;
    tod_game_tick(g, &transfer);
    CHECK(g->inv[0].equipped_by == 2 && g->party[1].weapon_class == TOD_WEAPON_SWORD && !g->party[1].is_ranged);
    g->inv[0].kind = TOD_LOOT_SWORD;
    tod_game_recompute_hero_gear(g, 2);
    CHECK(g->party[2].weapon_class == TOD_WEAPON_SWORD && !g->party[2].is_ranged);
    transfer.equip_target = 2;
    tod_game_tick(g, &transfer);
    CHECK(g->inv[0].equipped_by == 1 && g->party[2].weapon_class == TOD_WEAPON_BOW && g->party[2].is_ranged);
cleanup:
    free(buf);
    if (g) tod_game_shutdown(g);
    if (loaded) tod_game_shutdown(loaded);
    free(g); free(loaded);
    return result;
}
