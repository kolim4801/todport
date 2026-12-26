#include "sim/game.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define CHECK(x) do { if (!(x)) { fprintf(stderr, "line %d: %s\n", __LINE__, #x); return 1; } } while (0)
int main(void)
{
    tod_game *g = calloc(1, sizeof *g), *loaded = calloc(1, sizeof *loaded);
    CHECK(g && loaded);
    tod_game_init_synthetic(g, 42, 640, 480);
    tod_game_init_synthetic(loaded, 43, 640, 480);
    uint64_t digest = tod_game_digest(g);
    g->party[0].status.poison_ticks = 1; CHECK(tod_game_digest(g) != digest);
    g->party[0].status.poison_ticks = 0; g->party[0].status.poison_dmg = 1; CHECK(tod_game_digest(g) != digest);
    g->party[0].status.poison_dmg = 0; g->party[0].status.poison_owner = 1; CHECK(tod_game_digest(g) != digest);
    g->party[0].status.poison_owner = 0; g->antidote_potions = 1; CHECK(tod_game_digest(g) != digest);
    g->antidote_potions = 0; g->restorative_potions = 1; CHECK(tod_game_digest(g) != digest);
    g->restorative_potions = 0; CHECK(tod_game_digest(g) == digest);
    g->actor_count = 0;
    g->party[0].hp = 1; g->gold = 100;
    g->inv[0].durability = 13;
    tod_game_hero party_before[TOD_GAME_PARTY], reserves_before[TOD_GAME_RESERVES];
    memcpy(party_before, g->party, sizeof party_before);
    memcpy(reserves_before, g->reserves, sizeof reserves_before);
    g->actors[0] = (tod_game_actor){.active = true, .alive = true, .hostile = true,
        .x = g->party[0].x + INT64_C(200) * 65536, .y = g->party[0].y};
    g->actor_count = 1;
    CHECK(!tod_services_can_access(g, TOD_SVC_PRIEST_HEAL_PARTY));
    CHECK(!tod_services_exec(g, TOD_SVC_PRIEST_HEAL_PARTY, 0, 0));
    CHECK(!tod_services_exec(g, TOD_SVC_SMITH_REPAIR_ALL, 0, 0));
    CHECK(!tod_services_exec(g, TOD_SVC_SWAP_RESERVE, 0, 0));
    CHECK(g->gold == 100 && g->inv[0].durability == 13);
    CHECK(!memcmp(party_before, g->party, sizeof party_before));
    CHECK(!memcmp(reserves_before, g->reserves, sizeof reserves_before));
    g->actor_count = 0;
    g->in_procedural_dungeon = true;
    CHECK(!tod_services_exec(g, TOD_SVC_PRIEST_HEAL_PARTY, 0, 0));
    g->in_procedural_dungeon = false;
    g->gold = 0; g->level_loaded = true;
    strcpy(g->level_name, "Wilderness");
    CHECK(!tod_services_exec(g, TOD_SVC_PRIEST_HEAL_PARTY, 0, 0));
    strcpy(g->level_name, "Shrine");
    CHECK(tod_services_exec(g, TOD_SVC_PRIEST_HEAL_PARTY, 0, 0));
    g->level_loaded = false;
    CHECK(!strcmp(g->reserves[0].id, "Berserker") && !strcmp(g->reserves[1].id, "Brick") && !strcmp(g->reserves[2].id, "Ninja"));
    g->inv[0].equipped_by = 0; g->inv[1].equipped_by = 4;
    int64_t x = g->party[0].x, y = g->party[0].y;
    g->party[0].target_actor = 1; g->reserves[0].target_actor = 2;
    CHECK(tod_services_exec(g, TOD_SVC_SWAP_RESERVE, 0, 0));
    CHECK(g->party[0].target_actor == -1 && g->reserves[0].target_actor == -1);
    CHECK(!strcmp(g->party[0].id, "Berserker") && g->party[0].x == x && g->party[0].y == y);
    CHECK(g->inv[0].equipped_by == 4 && g->inv[1].equipped_by == 0);
    g->gold = 10000; g->reserves[0].alive = false; g->reserves[0].hp = 0;
    g->hardcore_enabled = true; CHECK(!tod_services_exec(g, TOD_SVC_REVIVE_HERO, 4, 0));
    g->hardcore_enabled = false; CHECK(tod_services_exec(g, TOD_SVC_REVIVE_HERO, 4, 0));
    CHECK(g->reserves[0].alive && g->reserves[0].hp == g->reserves[0].max_hp);
    g->inv[0].durability = 13; CHECK(tod_services_repair_cost(g) == 87);
    CHECK(tod_services_exec(g, TOD_SVC_SMITH_REPAIR_ALL, 0, 0)); CHECK(g->inv[0].durability == 100);
    CHECK(tod_services_exec(g, TOD_SVC_SMITH_FORGE_BOW, 0, 0)); CHECK(g->inv[2].kind == TOD_LOOT_BOW);
    g->inv[3] = (tod_game_item){.occupied = true, .kind = TOD_LOOT_COMPONENT, .potency = 10, .equipped_by = -1};
    int32_t bonus = g->inv[2].bonus_dmg;
    CHECK(tod_services_exec(g, TOD_SVC_SMITH_CUSTOMIZE, 2, 3));
    CHECK(!g->inv[3].occupied && g->inv[2].bonus_dmg == bonus + 9);
    CHECK(tod_services_exec(g, TOD_SVC_SMITH_SELL, 2, 0)); CHECK(!g->inv[2].occupied);
    g->party[0].hp = 1; g->party[0].status.burn_ticks = 10;
    CHECK(tod_services_exec(g, TOD_SVC_PRIEST_HEAL_PARTY, 0, 0));
    CHECK(g->party[0].hp == g->party[0].max_hp && !g->party[0].status.burn_ticks);
    CHECK(tod_services_exec(g, TOD_SVC_PRIEST_BUY_HP, 0, 0));
    CHECK(tod_services_exec(g, TOD_SVC_PRIEST_BUY_KI, 0, 0));
    int32_t gold = g->gold;
    CHECK(tod_services_exec(g, TOD_SVC_PRIEST_BUY_ANTIDOTE, 0, 0));
    CHECK(tod_services_exec(g, TOD_SVC_PRIEST_BUY_RESTORATIVE, 0, 0));
    CHECK(g->gold == gold - 155 && g->antidote_potions == 1 && g->restorative_potions == 1);
    tod_game_cmd cmd = TOD_GAME_CMD_IDLE;
    g->party[0].status.poison_ticks = 40; g->party[0].status.poison_dmg = 5;
    cmd.use_antidote = true; tod_game_tick(g, &cmd);
    CHECK(!g->antidote_potions && !g->party[0].status.poison_ticks && !g->party[0].status.poison_dmg);
    cmd.use_antidote = false; cmd.use_restorative = true;
    g->party[0].hp = 1; g->party[0].ki = 1;
    g->party[0].status.poison_ticks = 40; g->party[0].status.poison_dmg = 5;
    g->party[0].status.burn_ticks = 40; g->party[0].status.burn_dmg = 5;
    tod_game_tick(g, &cmd);
    CHECK(!g->restorative_potions && g->party[0].hp == g->party[0].max_hp && g->party[0].ki == g->party[0].max_ki);
    CHECK(!g->party[0].status.poison_ticks && !g->party[0].status.burn_ticks && !g->party[0].status.burn_dmg);
    g->inv[3] = (tod_game_item){.occupied = true, .kind = TOD_LOOT_COMPONENT, .equipped_by = -1};
    bonus = g->inv[0].bonus_dmg; gold = g->gold;
    CHECK(!tod_services_exec(g, TOD_SVC_SMITH_SOCKET, 0, 0));
    CHECK(tod_services_exec(g, TOD_SVC_SMITH_SOCKET, 0, 3));
    CHECK(g->gold == gold - 75 && !g->inv[3].occupied && g->inv[0].bonus_dmg == bonus + 5);
    CHECK(!strcmp(g->inv[0].affix_tag, "Socketed"));
    for (size_t i = 0; i < TOD_GAME_PARTY; ++i) {
        g->party[i].status.poison_ticks = 40; g->party[i].status.poison_dmg = 5;
    }
    g->party[0].status.shield_ticks = 1000; g->party[0].status.shield_power = 30;
    CHECK(tod_services_exec(g, TOD_SVC_PRIEST_OFFERING, 0, 0));
    for (size_t i = 0; i < TOD_GAME_PARTY; ++i) if (g->party[i].alive) {
        CHECK(g->party[i].status.shield_ticks >= 900 && g->party[i].status.shield_power >= 8);
        CHECK(g->party[i].status.haste_ticks >= 450);
        CHECK(!g->party[i].status.poison_ticks && !g->party[i].status.poison_dmg);
    }
    CHECK(g->party[0].status.shield_ticks == 1000 && g->party[0].status.shield_power == 30 && g->audio_event_count > 0);
    g->inv[0].durability = 37; g->reserves[0].status.shield_ticks = 123;
    g->antidote_potions = 2; g->restorative_potions = 3;
    g->party[0].status.poison_ticks = 42; g->party[0].status.poison_dmg = 7;
    uint8_t *buf = NULL; size_t len = 0;
    CHECK(tod_game_save_encode(g, &buf, &len) == 0);
    CHECK(tod_game_save_decode(loaded, buf, len) == 0);
    CHECK(loaded->antidote_potions == 2 && loaded->restorative_potions == 3);
    CHECK(loaded->party[0].status.poison_ticks == 42 && loaded->party[0].status.poison_dmg == 7);
    CHECK(!strcmp(loaded->reserves[0].id, "Leader") && loaded->reserves[0].status.shield_ticks == 123);
    CHECK(loaded->inv[0].equipped_by == 4 && loaded->inv[0].durability == 37 && loaded->inv[0].max_durability == 100);
    free(buf); tod_game_shutdown(g); tod_game_shutdown(loaded); free(g); free(loaded); return 0;
}
