/* SPDX-License-Identifier: GPL-3.0-or-later */
#include <ctype.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "core/sha256.h"
#include "render/world_view.h"

#define CHECK(expr) do {                                                      \
    if (!(expr)) {                                                            \
        fprintf(stderr, "%s:%d: %s failed\n", __func__, __LINE__, #expr);      \
        result = 1;                                                           \
        goto cleanup;                                                         \
    }                                                                         \
} while (0)

enum { PATH_CAP = 4096, WIDTH = 640, HEIGHT = 480, FP = 65536 };

static const tod_game_cmd idle = {
    .select_hero = -1, .equip_inv_idx = -1, .teleport_gate_idx = -1
};

static bool make_path(char path[PATH_CAP], const char *dir, const char *name)
{
    int n = snprintf(path, PATH_CAP, "%s/%s", dir, name);
    return n >= 0 && n < PATH_CAP;
}

static int remove_file(const char *path)
{
    if (!*path || remove(path) == 0 || errno == ENOENT)
        return 0;
    perror(path);
    return 1;
}

static int test_mod_overlay(const char *private_dir)
{
    const struct {
        const char *name;
        tod_difficulty expected;
    } valid[] = {
        {"base", TOD_DIFF_BASE}, {"Easy", TOD_DIFF_EASY},
        {"medium", TOD_DIFF_MEDIUM}, {"HARD", TOD_DIFF_HARD}, {"3", TOD_DIFF_HARD}
    };
    const char *const invalid[] = {"nightmare", "", NULL};
    char path[PATH_CAP] = "", resolved[PATH_CAP] = "stale path";
    uint8_t digest[32];
    int result = 0;

    for (size_t i = 0; i < sizeof valid / sizeof valid[0]; ++i) {
        tod_difficulty diff;
        CHECK(tod_difficulty_parse(valid[i].name, &diff) && diff == valid[i].expected);
    }
    for (size_t i = 0; i < sizeof invalid / sizeof invalid[0]; ++i) {
        tod_difficulty diff;
        CHECK(!tod_difficulty_parse(invalid[i], &diff));
    }
    CHECK(tod_difficulty_expected_sha256(TOD_DIFF_BASE) == NULL);
    for (int diff = TOD_DIFF_EASY; diff <= TOD_DIFF_HARD; ++diff) {
        const char *hex = tod_difficulty_expected_sha256((tod_difficulty)diff);
        CHECK(hex && strlen(hex) == 64);
        for (size_t i = 0; i < 64; ++i)
            CHECK(isxdigit((unsigned char)hex[i]));
    }

    CHECK(make_path(path, private_dir, "Patch3.lot"));
    CHECK(tod_platform_write_atomic(path, "badlot", sizeof "badlot" - 1) == 0);
    CHECK(tod_mod_overlay_resolve_and_verify(private_dir, TOD_DIFF_HARD,
                                            resolved, sizeof resolved, digest) == -1);
    CHECK(resolved[0] == '\0');

cleanup:
    return result | remove_file(path);
}

static int test_profile_and_locks(const char *private_dir)
{
    const char *const names[] = {
        "endgame_softcore.lock", "endgame_hardcore.lock", "endgame_softcore.todprof",
        "not_a_dir"
    };
    tod_platform_lock *lk1 = NULL, *lk2 = NULL, *hlk = NULL;
    tod_endgame_profile sc = {0}, sc2 = {0}, hc = {0};
    uint64_t first, second, hc_id, living_id, last_id = 0, extra_id;
    uint8_t *buf = NULL;
    size_t len = 0;
    char path[PATH_CAP];
    int result = 0;

    CHECK(tod_endgame_profile_open_and_load(private_dir, false, &sc, &lk1) == 0);
    CHECK(tod_endgame_profile_open_and_load(private_dir, false, &sc2, &lk2) != 0);
    CHECK(tod_endgame_profile_open_and_load(private_dir, true, &hc, &hlk) == 0);
    CHECK(lk1 && !lk2 && hlk && !sc.hardcore && hc.hardcore);
    CHECK(tod_endgame_profile_alloc_clan_id(&sc, &first) == 0 && first == 1);
    CHECK(tod_endgame_profile_commit(private_dir, false, &sc) == 0 && sc.revision == 1);
    CHECK(tod_endgame_profile_alloc_clan_id(&sc, &second) == 0 && second == first + 1);
    sc.stash[3] = (tod_endgame_item_record){
        .occupied = true, .kind = TOD_LOOT_SWORD, .rarity = TOD_RARITY_RARE,
        .bonus_dmg = 7, .codex_id = 0, .name = "Vault sword", .affix_tag = "Test"
    };
    CHECK(tod_endgame_codex_record(&sc, 0));
    CHECK(tod_endgame_profile_commit(private_dir, false, &sc) == 0 && sc.revision == 2);

    sc.living_hardcore_clans = 1;
    tod_endgame_profile_release_clan_id(&sc, 0);
    CHECK(sc.living_hardcore_clans == 1);
    sc.living_hardcore_clans = 0;
    tod_endgame_profile_release_clan_id(&hc, 0);
    CHECK(hc.living_hardcore_clans == 0);
    CHECK(tod_endgame_profile_alloc_clan_id(&hc, &hc_id) == 0 && hc_id == first);
    const uint64_t fallen_nonce = tod_endgame_profile_clan_nonce(&hc, hc_id);
    CHECK(fallen_nonce != 0);
    CHECK(!tod_endgame_profile_is_fallen(&hc, hc_id));
    CHECK(tod_endgame_profile_record_fallen(&hc, hc_id) == 0);
    CHECK(tod_endgame_profile_record_fallen(&hc, hc_id) == 0 && hc.fallen_count == 1);
    CHECK(tod_endgame_profile_is_fallen(&hc, hc_id));
    CHECK(!tod_endgame_profile_is_fallen(&hc, second));
    CHECK(!tod_endgame_profile_is_fallen(&sc, hc_id));
    CHECK(tod_endgame_profile_alloc_clan_id(&hc, &living_id) == 0);
    const uint64_t living_nonce = tod_endgame_profile_clan_nonce(&hc, living_id);
    CHECK(living_nonce != 0);
    for (size_t i = 1; i < TOD_ENDGAME_FALLEN_MAX - 1; ++i)
        CHECK(tod_endgame_profile_alloc_clan_id(&hc, &last_id) == 0);
    CHECK(hc.fallen_count == 1 && hc.living_hardcore_clans == TOD_ENDGAME_FALLEN_MAX - 1);
    CHECK(tod_endgame_profile_alloc_clan_id(&hc, &extra_id) != 0);
    CHECK(tod_endgame_profile_record_fallen(&hc, last_id) == 0);
    CHECK(hc.fallen_count == 2 && hc.living_hardcore_clans == TOD_ENDGAME_FALLEN_MAX - 2);
    const uint64_t next_clan_id = hc.next_clan_id;
    const uint64_t wrong_nonce = living_nonce == UINT64_MAX ? living_nonce - 1 : living_nonce + 1;
    CHECK(tod_endgame_profile_restore_clan(&hc, living_id, wrong_nonce) != 0);
    CHECK(tod_endgame_profile_restore_clan(&hc, hc_id, fallen_nonce) != 0);
    CHECK(tod_endgame_profile_clan_nonce(&hc, living_id) == living_nonce);
    CHECK(tod_endgame_profile_clan_nonce(&hc, hc_id) == 0);
    CHECK(hc.living_hardcore_clans == TOD_ENDGAME_FALLEN_MAX - 2);
    tod_endgame_profile_release_clan_id(&hc, living_id);
    CHECK(tod_endgame_profile_clan_nonce(&hc, living_id) == 0);
    CHECK(hc.living_hardcore_clans == TOD_ENDGAME_FALLEN_MAX - 3);
    CHECK(hc.fallen_count == 2 && hc.next_clan_id == next_clan_id);
    CHECK(tod_endgame_profile_restore_clan(&hc, living_id, living_nonce) == 0);
    CHECK(tod_endgame_profile_clan_nonce(&hc, living_id) == living_nonce);
    CHECK(hc.living_hardcore_clans == TOD_ENDGAME_FALLEN_MAX - 2);
    CHECK(tod_endgame_profile_reserve_living_clan(&hc) != 0);
    tod_endgame_profile_release_clan_id(&hc, living_id);
    CHECK(tod_endgame_profile_clan_nonce(&hc, living_id) == 0);
    CHECK(hc.living_hardcore_clans == TOD_ENDGAME_FALLEN_MAX - 3);
    CHECK(tod_endgame_profile_reserve_living_clan(&hc) == 0);
    CHECK(hc.living_hardcore_clans == TOD_ENDGAME_FALLEN_MAX - 2);
    CHECK(hc.fallen_count == 2 && hc.next_clan_id == next_clan_id);
    CHECK(tod_endgame_profile_reserve_living_clan(&hc) != 0);
    CHECK(hc.living_hardcore_clans == TOD_ENDGAME_FALLEN_MAX - 2);
    CHECK(hc.fallen_count == 2 && hc.next_clan_id == next_clan_id);
    tod_endgame_profile_release_clan_id(&hc, 0);
    CHECK(hc.living_hardcore_clans == TOD_ENDGAME_FALLEN_MAX - 3);
    CHECK(tod_endgame_profile_alloc_clan_id(&hc, &extra_id) == 0 && extra_id == next_clan_id);
    CHECK(tod_endgame_profile_clan_nonce(&hc, extra_id) != 0);

    CHECK(make_path(path, private_dir, "not_a_dir"));
    CHECK(tod_platform_write_atomic(path, "file", sizeof "file" - 1) == 0);
    const uint64_t generation = hc.generation;
    hc.revision = UINT64_MAX;
    CHECK(tod_endgame_profile_commit(path, true, &hc) != 0);
    CHECK(hc.generation == generation && hc.revision == UINT64_MAX);

    tod_platform_lock_release(lk1);
    lk1 = NULL;
    CHECK(tod_endgame_profile_open_and_load(private_dir, false, &sc2, &lk2) == 0);
    CHECK(sc2.generation == 1 && sc2.revision == 2 && sc2.next_clan_id == second + 1);
    CHECK(sc2.codex_discovered == 1);
    const tod_endgame_item_record *saved = &sc2.stash[3];
    CHECK(saved->occupied && saved->kind == TOD_LOOT_SWORD && saved->rarity == TOD_RARITY_RARE);
    CHECK(saved->bonus_dmg == 7 && saved->codex_id == 0);
    CHECK(strcmp(saved->name, "Vault sword") == 0 && strcmp(saved->affix_tag, "Test") == 0);

    CHECK(make_path(path, private_dir, "endgame_softcore.todprof"));
    CHECK(tod_platform_read_file(path, TOD_ENDGAME_PROFILE_MAX_BYTES, &buf, &len) == 0);
    CHECK(tod_endgame_profile_decode(&sc, false, buf, len) == 0);
    CHECK(tod_endgame_profile_decode(&hc, true, buf, len) == -1);
    CHECK(len > 0);
    buf[len - 1] ^= 1;
    CHECK(tod_endgame_profile_decode(&sc, false, buf, len) == -1);

    sc2.revision = UINT64_MAX;
    CHECK(tod_endgame_profile_commit(private_dir, false, &sc2) == 0);
    CHECK(sc2.generation == 2 && sc2.revision == 1);
    sc2.generation = sc2.revision = UINT64_MAX;
    CHECK(tod_endgame_profile_commit(private_dir, false, &sc2) == -1);
    CHECK(sc2.generation == UINT64_MAX && sc2.revision == UINT64_MAX);
    sc2.next_clan_id = UINT64_MAX;
    CHECK(tod_endgame_profile_alloc_clan_id(&sc2, &second) == -1);
    CHECK(sc2.next_clan_id == UINT64_MAX);

cleanup:
    free(buf);
    tod_endgame_profile_shutdown(&sc);
    tod_endgame_profile_shutdown(&sc2);
    tod_endgame_profile_shutdown(&hc);
    tod_platform_lock_release(lk1);
    tod_platform_lock_release(lk2);
    tod_platform_lock_release(hlk);
    for (size_t i = 0; i < sizeof names / sizeof names[0]; ++i) {
        if (make_path(path, private_dir, names[i]))
            result |= remove_file(path);
        else
            result = 1;
    }
    return result;
}

static const tod_endgame_entrance *find_entrance(const tod_game *g, tod_entrance_kind kind)
{
    for (size_t i = 0; i < g->entrance_count; ++i)
        if (g->entrances[i].active && g->entrances[i].kind == kind)
            return &g->entrances[i];
    return NULL;
}

static bool has_prop(const tod_game *g, tod_endgame_prop_kind kind, const char *label)
{
    for (size_t i = 0; i < g->prop_count; ++i)
        if (g->props[i].active && g->props[i].kind == kind &&
            strcmp(g->props[i].label, label) == 0)
            return true;
    return false;
}

static const tod_endgame_prop *find_chest(const tod_game *g)
{
    for (size_t i = 0; i < g->prop_count; ++i)
        if (g->props[i].active && g->props[i].kind == TOD_PROP_CHEST)
            return &g->props[i];
    return NULL;
}

static int enter(tod_game *g, tod_entrance_kind kind)
{
    const tod_endgame_entrance *e = find_entrance(g, kind);
    int result = 0;
    CHECK(e);
    tod_game_hero *hero = &g->party[g->active_hero];
    hero->x = (int64_t)e->x * FP;
    hero->y = (int64_t)e->y * FP;
    tod_game_cmd cmd = idle;
    cmd.interact_pressed = true;
    uint32_t transitions = g->transitions;
    tod_game_tick(g, &cmd);
    CHECK(g->transitions == transitions + 1);

cleanup:
    return result;
}

static int test_coop(tod_game *g)
{
    int64_t x[TOD_GAME_PARTY], y[TOD_GAME_PARTY];
    int result = 0;
    tod_game_set_coop_players(g, 4);
    CHECK(g->coop_players == 4 && g->active_hero == 0);
    for (size_t i = 0; i < TOD_GAME_PARTY; ++i) {
        x[i] = g->party[i].x;
        y[i] = g->party[i].y;
    }
    tod_game_cmd cmd = idle;
    cmd.move_dx = -1;
    cmd.seat_move_dx[1] = 1;
    cmd.seat_move_dy[2] = -1;
    cmd.seat_move_dy[3] = 1;
    cmd.select_hero = 1;
    for (int tick = 0; tick < 40; ++tick) {
        tod_game_tick(g, &cmd);
        CHECK(g->active_hero == 0);
        for (size_t i = 0; i < TOD_GAME_PARTY; ++i) {
            const tod_game_hero *h = &g->party[i];
            int64_t l, t, r, b;
            CHECK(h->alive && g->coop.hero[i].flags == TOD_COOP_GUARDED);
            tod_coop_safe_rect(&g->coop, (int)i, &l, &t, &r, &b);
            CHECK(h->x >= l && h->x <= r && h->y >= t && h->y <= b);
        }
    }
    CHECK(g->party[0].x < x[0] && g->party[1].x > x[1]);
    CHECK(g->party[2].y < y[2] && g->party[3].y > y[3]);

cleanup:
    tod_game_set_coop_players(g, 1);
    return result;
}

static int test_coop_living_owner(void)
{
    tod_game *g = calloc(1, sizeof *g);
    int result = 0;

    CHECK(g);
    tod_game_init_synthetic(g, 777, WIDTH, HEIGHT);
    tod_game_enable_endgame(g, TOD_DIFF_HARD, false, 777, 1, NULL, 1);
    tod_game_set_coop_players(g, 4);
    CHECK(g->coop_players == 4 && g->active_hero == 0);

    g->party[0].alive = false;
    g->party[0].hp = 0;
    tod_game_hero *hero = &g->party[1];
    hero->alive = true;
    hero->hp = 10;
    hero->max_hp = 100;
    /* Put the loot and shrine within reach of Seat 1 alone. */
    hero->x -= 128 * FP;
    const int64_t x = hero->x;
    const int32_t px = (int32_t)(x / FP), py = (int32_t)(hero->y / FP);
    g->actor_count = 0;
    g->entrance_count = 0;
    g->prop_count = 1;
    g->props[0] = (tod_endgame_prop){
        .active = true, .kind = TOD_PROP_HEAL_SHRINE, .x = px, .y = py,
        .label = "Healing Shrine"
    };
    memset(g->loot, 0, sizeof g->loot);
    g->loot[0] = (tod_game_loot){
        .active = true, .kind = TOD_LOOT_SWORD, .x = px, .y = py,
        .value = 3, .codex_id = UINT8_MAX, .name = "Ground Sword"
    };
    memset(g->inv, 0, sizeof g->inv);
    g->inv[0] = (tod_game_item){
        .occupied = true, .kind = TOD_LOOT_SWORD, .value = 2, .bonus_dmg = 2,
        .equipped_by = -1, .codex_id = UINT8_MAX, .name = "Bag Sword"
    };
    g->health_potions = 1;

    tod_game_cmd cmd = idle;
    cmd.move_dx = 1;
    cmd.use_hp_potion = true;
    cmd.pickup_pressed = true;
    cmd.equip_inv_idx = 0;
    tod_game_tick(g, &cmd);
    CHECK(g->active_hero == 0 && !g->party[0].alive);
    CHECK(hero->x == x);
    CHECK(hero->hp > 10 && g->health_potions == 0);
    CHECK(!g->loot[0].active && g->inv[1].occupied && g->inv[1].kind == TOD_LOOT_SWORD);
    CHECK(strcmp(g->inv[1].name, "Ground Sword") == 0);
    CHECK(g->inv[0].equipped_by == 1);

    cmd = idle;
    cmd.interact_pressed = true;
    CHECK(!g->props[0].used);
    tod_game_tick(g, &cmd);
    CHECK(g->props[0].used && g->active_hero == 0 && !g->party[0].alive);

cleanup:
    tod_game_shutdown(g);
    free(g);
    return result;
}

static int test_coop_camera_succession(void)
{
    tod_game *g=calloc(1,sizeof *g), *loaded=calloc(1,sizeof *loaded);
    tod_game_cmd cmd=idle; uint8_t *buf=NULL; size_t len=0; int result=0;
    CHECK(g && loaded);
    tod_game_init_synthetic(g,909,WIDTH,HEIGHT); tod_game_init_synthetic(loaded,910,WIDTH,HEIGHT);
    tod_game_set_coop_players(g,4); CHECK(g->coop_players==4);
    tod_game_set_coop_players(g,8); CHECK(g->coop_players==4);
    cmd.cam_request=1u<<2; cmd.cam_accept=1u; tod_game_tick(g,&cmd);
    cmd=idle;
    for(int i=0;i<5;++i){tod_game_tick(g,&cmd); CHECK(g->coop.cam_owner==2);}
    CHECK(tod_game_save_encode(g,&buf,&len)==0 && tod_game_save_decode(loaded,buf,len)==0);
    CHECK(loaded->coop.cam_owner==2);
    for(int i=0;i<3;++i){tod_game_tick(loaded,&cmd); CHECK(loaded->coop.cam_owner==2);}
    g->party[2].alive=false; g->party[2].hp=0; g->party[0].alive=false; g->party[0].hp=0;
    tod_game_tick(g,&cmd); CHECK(g->coop.cam_owner==1);
    g->antidote_potions=1; g->restorative_potions=1;
    g->party[1].status.poison_ticks=5; g->party[1].hp=g->party[1].max_hp-20;
    cmd.use_antidote=true; cmd.use_restorative=true; tod_game_tick(g,&cmd);
    CHECK(g->party[1].status.poison_ticks==0 && g->party[1].hp==g->party[1].max_hp);
    CHECK(g->antidote_potions==0 && g->restorative_potions==0);
    g->party[1].spell_lvl[TOD_SPELL_HEAL]=1; g->party[1].selected_spell=TOD_SPELL_HEAL;
    g->party[1].spell_cd=0; g->party[1].ki=g->party[1].max_ki; g->party[1].hp-=20;
    cmd=idle; cmd.cast_spell=true; cmd.cast_spell_id=(uint8_t)(TOD_SPELL_HEAL+1); cmd.cast_target_x=(int32_t)(g->party[1].x/FP); cmd.cast_target_y=(int32_t)(g->party[1].y/FP);
    tod_game_tick(g,&cmd); CHECK(g->party[1].hp>g->party[1].max_hp-20);
    cmd=idle; g->actor_count=0; g->gold=100000;
    g->party[0].x=1400*FP; g->party[0].y=1000*FP; g->coop.hero[0].x=g->party[0].x; g->coop.hero[0].y=g->party[0].y;
    CHECK(tod_services_exec(g,TOD_SVC_REVIVE_HERO,0,0));
    CHECK(g->party[0].alive);
    tod_game_tick(g, &cmd);
    int64_t l,t,r,b; tod_coop_safe_rect(&g->coop,0,&l,&t,&r,&b);
    CHECK(g->party[0].x>=l && g->party[0].x<=r && g->party[0].y>=t && g->party[0].y<=b);
    CHECK(!tod_game_world_blocked(g,(int32_t)(g->party[0].x/FP),(int32_t)(g->party[0].y/FP)));
cleanup:
    free(buf); if(g)tod_game_shutdown(g); if(loaded)tod_game_shutdown(loaded); free(g); free(loaded); return result;
}

static int test_coop_equip_target(void)
{
    tod_game *g = calloc(1, sizeof *g);
    int result = 0;

    CHECK(g);
    tod_game_init_synthetic(g, 777, WIDTH, HEIGHT);
    tod_game_set_coop_players(g, 4);
    CHECK(g->coop_players == 4 && g->active_hero == 0);
    for (size_t i = 0; i < TOD_GAME_PARTY; ++i)
        CHECK(g->party[i].alive);

    const int32_t h0_min = g->party[0].weapon_min;
    const int32_t h1_min = g->party[1].weapon_min;
    const int32_t h3_arm = g->party[3].armor_def;
    memset(g->inv, 0, sizeof g->inv);
    g->inv[0] = (tod_game_item){
        .occupied = true, .kind = TOD_LOOT_SWORD, .bonus_dmg = 7,
        .equipped_by = -1, .codex_id = UINT8_MAX, .name = "Test Sword"
    };
    g->inv[1] = (tod_game_item){
        .occupied = true, .kind = TOD_LOOT_ARMOR, .bonus_arm = 9,
        .equipped_by = -1, .codex_id = UINT8_MAX, .name = "Test Armor"
    };

    tod_game_cmd cmd = idle;
    cmd.equip_inv_idx = 0;
    cmd.equip_target = 2;
    tod_game_tick(g, &cmd);
    CHECK(g->inv[0].equipped_by == 1 && g->party[1].weapon_min == h1_min + 7);
    CHECK(g->party[0].weapon_min == h0_min && g->active_hero == 0);

    cmd.equip_inv_idx = 1;
    cmd.equip_target = 4;
    tod_game_tick(g, &cmd);
    CHECK(g->inv[1].equipped_by == 3 && g->party[3].armor_def == h3_arm + 9);
    CHECK(g->party[0].weapon_min == h0_min && g->active_hero == 0);

cleanup:
    tod_game_shutdown(g);
    free(g);
    return result;
}

static int test_dual_stat_uniques(void)
{
    const struct {
        uint8_t id;
        const char *name;
        tod_loot_kind kind;
        int32_t dmg, arm;
    } uniques[] = {
        {3, "Honjo Masamune", TOD_LOOT_SWORD, 20, 3},
        {14, "Oda Demonsteel Mail", TOD_LOOT_ARMOR, 3, 20}
    };
    const size_t count = sizeof uniques / sizeof uniques[0];
    tod_endgame_profile prof = {0};
    uint64_t clan_id;
    tod_game *source = calloc(1, sizeof *source);
    tod_game *loaded = calloc(1, sizeof *loaded);
    uint8_t *buf = NULL;
    size_t len = 0;
    int result = 0;

    CHECK(source && loaded);
    tod_endgame_profile_init(&prof, false);
    CHECK(tod_endgame_profile_alloc_clan_id(&prof, &clan_id) == 0);
    tod_game_init_synthetic(source, 42, WIDTH, HEIGHT);
    tod_game_enable_endgame(source, TOD_DIFF_HARD, false, 42, 1, &prof, clan_id);
    memset(source->loot, 0, sizeof source->loot);
    memset(source->inv, 0, sizeof source->inv);
    for (size_t i = 0; i < count; ++i) {
        const tod_endgame_codex_def *def = tod_endgame_codex_get(uniques[i].id);
        CHECK(def && def->id == uniques[i].id && def->kind == uniques[i].kind);
        CHECK(strcmp(def->name, uniques[i].name) == 0);
        source->loot[i] = (tod_game_loot){
            .active = true, .kind = uniques[i].kind, .rarity = def->rarity,
            .x = (int32_t)(source->party[0].x / FP), .y = (int32_t)(source->party[0].y / FP),
            .value = def->kind == TOD_LOOT_ARMOR ? def->bonus_arm : def->bonus_dmg,
            .codex_id = def->id, .bonus_dmg = def->bonus_dmg, .bonus_arm = def->bonus_arm
        };
        snprintf(source->loot[i].name, sizeof source->loot[i].name, "%s", def->name);
    }

    CHECK(tod_game_save_encode(source, &buf, &len) == 0);
    tod_game_init_synthetic(loaded, 42, WIDTH, HEIGHT);
    tod_game_enable_endgame(loaded, TOD_DIFF_HARD, false, 42, 1, &prof, clan_id);
    CHECK(tod_game_save_decode(loaded, buf, len) == 0);
    for (size_t i = 0; i < count; ++i) {
        const tod_game_loot *loot = &loaded->loot[i];
        CHECK(loot->active && loot->kind == uniques[i].kind && loot->codex_id == uniques[i].id);
        CHECK(loot->bonus_dmg == uniques[i].dmg && loot->bonus_arm == uniques[i].arm);
    }

    tod_game_cmd cmd = idle;
    cmd.pickup_pressed = true;
    tod_game_tick(loaded, &cmd);
    const tod_game_hero *hero = &loaded->party[0];
    for (size_t i = 0; i < count; ++i) {
        const tod_game_item *item = &loaded->inv[i];
        CHECK(!loaded->loot[i].active && item->occupied && item->codex_id == uniques[i].id);
        CHECK(item->bonus_dmg == uniques[i].dmg && item->bonus_arm == uniques[i].arm);
        const int32_t weapon_min = hero->weapon_min, weapon_max = hero->weapon_max;
        const int32_t armor_def = hero->armor_def;
        cmd = idle;
        cmd.equip_inv_idx = (int8_t)i;
        tod_game_tick(loaded, &cmd);
        CHECK(item->equipped_by == 0);
        CHECK(hero->weapon_min == weapon_min + uniques[i].dmg);
        CHECK(hero->weapon_max == weapon_max + uniques[i].dmg);
        CHECK(hero->armor_def == armor_def + uniques[i].arm);

        /* Equip plain gear of the same kind to free the unique for deposit. */
        loaded->inv[count + i] = (tod_game_item){
            .occupied = true, .kind = uniques[i].kind, .equipped_by = -1, .codex_id = UINT8_MAX
        };
        cmd.equip_inv_idx = (int8_t)(count + i);
        tod_game_tick(loaded, &cmd);
        cmd = idle;
        cmd.inv_to_stash_idx = (int8_t)(i + 1);
        tod_game_tick(loaded, &cmd);
        tod_endgame_profile_finish_vault_tx(&prof);
        const tod_endgame_item_record *stored = &prof.stash[0];
        CHECK(!item->occupied && stored->occupied && stored->codex_id == uniques[i].id);
        CHECK(stored->bonus_dmg == uniques[i].dmg && stored->bonus_arm == uniques[i].arm);

        cmd = idle;
        cmd.stash_transfer_idx = 1;
        tod_game_tick(loaded, &cmd);
        tod_endgame_profile_finish_vault_tx(&prof);
        CHECK(!stored->occupied && item->occupied && item->codex_id == uniques[i].id);
        CHECK(item->bonus_dmg == uniques[i].dmg && item->bonus_arm == uniques[i].arm);
    }

cleanup:
    free(buf);
    tod_game_shutdown(source);
    tod_game_shutdown(loaded);
    tod_endgame_profile_shutdown(&prof);
    free(source);
    free(loaded);
    return result;
}

static int test_cube_and_vault(tod_game *g, const char *private_dir)
{
    int result = 0;
    uint8_t *pre_buf = NULL, *post_buf = NULL;
    size_t pre_len = 0, post_len = 0;
    char profile_path[PATH_CAP] = "", lock_path[PATH_CAP] = "";
    tod_endgame_profile committed = {0};
    tod_platform_lock *lock = NULL;
    tod_game *loaded = NULL;
    tod_game_cmd cmd = idle;
    tod_endgame_profile *prof = g->profile;
    const tod_endgame_item_record component = {
        .occupied = true, .kind = TOD_LOOT_COMPONENT, .rarity = TOD_RARITY_COMPONENT,
        .codex_id = UINT8_MAX, .name = "Demon Core"
    };
    const tod_endgame_item_record waystone = {
        .occupied = true, .kind = TOD_LOOT_WAYSTONE, .rarity = TOD_RARITY_WAYSTONE,
        .codex_id = UINT8_MAX, .waystone_depth = 2, .name = "Waystone"
    };
    const tod_endgame_item_record fragment = {
        .occupied = true, .kind = TOD_LOOT_UBER_FRAGMENT, .rarity = TOD_RARITY_UBER_FRAGMENT,
        .codex_id = UINT8_MAX, .name = "Uber fragment"
    };
    bool uber_ready = false;
    tod_endgame_item_record fragments[] = {fragment, fragment, fragment};

    memset(g->inv, 0, sizeof g->inv);
    memset(g->loot, 0, sizeof g->loot);
    const tod_endgame_codex_def *entry = tod_endgame_codex_get(0);
    CHECK(entry && prof->codex_discovered == 0);
    g->loot[0] = (tod_game_loot){
        .active = true, .kind = (tod_loot_kind)entry->kind, .rarity = entry->rarity,
        .x = (int32_t)(g->party[0].x / FP), .y = (int32_t)(g->party[0].y / FP),
        .value = entry->bonus_dmg, .codex_id = entry->id
    };
    snprintf(g->loot[0].name, sizeof g->loot[0].name, "%s", entry->name);
    cmd.pickup_pressed = true;
    tod_game_tick(g, &cmd);
    CHECK(!g->loot[0].active && g->inv[0].occupied && g->inv[0].codex_id == entry->id);
    CHECK(prof->codex_discovered == 1);

    cmd = idle;
    for (size_t i = 1; i <= 3; ++i)
        tod_game_item_from_record(&component, &g->inv[i]);
    cmd.cube_recipe = TOD_CUBE_UPGRADE_COMPONENTS + 1;
    tod_game_tick(g, &cmd);
    CHECK(g->inv[0].occupied && g->inv[1].occupied && g->inv[1].bonus_dmg == 4);
    CHECK(strcmp(g->inv[1].name, "Radiant Demon Core") == 0);
    CHECK(!g->inv[2].occupied && !g->inv[3].occupied);

    int32_t old_damage = g->inv[0].bonus_dmg;
    cmd.cube_recipe = TOD_CUBE_REFORGE_GEAR + 1;
    tod_game_tick(g, &cmd);
    CHECK(g->inv[0].occupied && g->inv[0].bonus_dmg > old_damage);
    CHECK(strcmp(g->inv[0].affix_tag, "Reforged") == 0 && !g->inv[1].occupied);

    for (size_t i = 1; i <= 3; ++i)
        tod_game_item_from_record(&waystone, &g->inv[i]);
    cmd.cube_recipe = TOD_CUBE_CRAFT_WAYSTONE + 1;
    tod_game_tick(g, &cmd);
    CHECK(g->inv[1].occupied && g->inv[1].waystone_depth == 4);
    CHECK(strcmp(g->inv[1].name, "Abyssal Waystone") == 0);
    CHECK(!g->inv[2].occupied && !g->inv[3].occupied);

    bool old_uber = g->uber_portal_open;
    g->uber_portal_open = true;
    for (size_t i = 2; i <= 4; ++i) {
        CHECK(!g->inv[i].occupied);
        tod_game_item_from_record(&fragment, &g->inv[i]);
        CHECK(g->inv[i].equipped_by == -1);
    }
    cmd = idle;
    cmd.cube_recipe = TOD_CUBE_OPEN_UBER + 1;
    tod_game_tick(g, &cmd);
    CHECK(g->uber_portal_open);
    for (size_t i = 2; i <= 4; ++i)
        CHECK(g->inv[i].occupied && g->inv[i].kind == TOD_LOOT_UBER_FRAGMENT);
    for (size_t i = 2; i <= 4; ++i)
        g->inv[i] = (tod_game_item){0};
    g->uber_portal_open = old_uber;

    cmd = idle;
    CHECK(g->vault_seq == 0 && prof->stash_seq == 0);
    CHECK(tod_game_save_encode(g, &pre_buf, &pre_len) == 0);
    cmd.inv_to_stash_idx = 2;
    tod_game_tick(g, &cmd);
    tod_endgame_profile_finish_vault_tx(prof);
    CHECK(prof->stash_seq == 1 && g->vault_seq == prof->stash_seq);
    CHECK(tod_game_save_decode(g, pre_buf, pre_len) != 0);
    CHECK(!g->inv[1].occupied && prof->stash[0].occupied);
    CHECK(prof->stash[0].waystone_depth == 4);
    const uint64_t deposited_seq = prof->stash_seq;
    cmd = idle;
    cmd.stash_transfer_idx = 1;
    tod_game_tick(g, &cmd);
    tod_endgame_profile_finish_vault_tx(prof);
    CHECK(!prof->stash[0].occupied && g->inv[1].occupied);
    CHECK(g->inv[1].kind == TOD_LOOT_WAYSTONE && g->inv[1].waystone_depth == 4);
    CHECK(strcmp(g->inv[1].name, "Abyssal Waystone") == 0);
    CHECK(prof->stash_seq == deposited_seq + 1 && g->vault_seq == prof->stash_seq);

    CHECK(make_path(profile_path, private_dir, "endgame_softcore.todprof"));
    CHECK(make_path(lock_path, private_dir, "endgame_softcore.lock"));
    CHECK(tod_endgame_profile_commit(private_dir, false, prof) == 0);
    CHECK(tod_game_save_encode(g, &post_buf, &post_len) == 0);
    CHECK(tod_endgame_profile_open_and_load(private_dir, false, &committed, &lock) == 0);
    CHECK(committed.revision == prof->revision && committed.stash_seq == prof->stash_seq);
    loaded = calloc(1, sizeof *loaded);
    CHECK(loaded);
    tod_game_init_synthetic(loaded, 777, WIDTH, HEIGHT);
    tod_game_enable_endgame(loaded, g->difficulty, false, 777, 1, &committed, 0);
    CHECK(tod_game_save_decode(loaded, post_buf, post_len) == 0);
    CHECK(loaded->vault_seq == committed.stash_seq && !committed.stash[0].occupied);
    const tod_game_item *withdrawn = &loaded->inv[1];
    CHECK(withdrawn->occupied && withdrawn->kind == TOD_LOOT_WAYSTONE);
    CHECK(withdrawn->waystone_depth == 4 && strcmp(withdrawn->name, "Abyssal Waystone") == 0);

    prof->stash[TOD_ENDGAME_STASH_MAX - 1] = (tod_endgame_item_record){
        .occupied = true, .kind = TOD_LOOT_SWORD, .rarity = TOD_RARITY_RARE,
        .codex_id = UINT8_MAX, .name = "Vault relic"
    };
    CHECK(!g->inv[2].occupied);
    cmd = idle;
    cmd.stash_transfer_idx = TOD_ENDGAME_STASH_MAX;
    tod_game_tick(g, &cmd);
    tod_endgame_profile_finish_vault_tx(prof);
    CHECK(!prof->stash[TOD_ENDGAME_STASH_MAX - 1].occupied);
    CHECK(g->inv[2].occupied && g->inv[2].kind == TOD_LOOT_SWORD &&
          g->inv[2].rarity == TOD_RARITY_RARE && strcmp(g->inv[2].name, "Vault relic") == 0);
    memset(&g->inv[2], 0, sizeof g->inv[2]);

    CHECK(tod_endgame_cube_transmute(fragments, 2, TOD_CUBE_OPEN_UBER,
                                    NULL, 1, &uber_ready, NULL, 0) == -1);
    CHECK(!uber_ready && fragments[0].occupied && fragments[1].occupied);
    CHECK(tod_endgame_cube_transmute(fragments, 3, TOD_CUBE_OPEN_UBER,
                                    NULL, 1, &uber_ready, NULL, 0) == 0);
    CHECK(uber_ready && !fragments[0].occupied && !fragments[1].occupied &&
          !fragments[2].occupied);
    for (size_t i = 2; i <= 4; ++i)
        tod_game_item_from_record(&fragment, &g->inv[i]);
    cmd = idle;
    cmd.cube_recipe = TOD_CUBE_OPEN_UBER + 1;
    tod_game_tick(g, &cmd);
    CHECK(g->uber_portal_open && find_entrance(g, TOD_ENTRANCE_UBER));
    CHECK(g->inv[0].occupied && g->inv[1].occupied);
    CHECK(!g->inv[2].occupied && !g->inv[3].occupied && !g->inv[4].occupied);
    CHECK(tod_game_activate_waystone(g, 1) == 0);
    CHECK(g->in_procedural_dungeon && g->dungeon_depth == 4 && !g->inv[1].occupied);

cleanup:
    tod_game_shutdown(loaded);
    tod_endgame_profile_shutdown(&committed);
    free(loaded);
    tod_platform_lock_release(lock);
    result |= remove_file(profile_path);
    result |= remove_file(lock_path);
    free(post_buf);
    free(pre_buf);
    return result;
}

static const tod_endgame_item_record journal_sword = {
    .occupied = true, .kind = TOD_LOOT_SWORD, .rarity = TOD_RARITY_RARE,
    .bonus_dmg = 7, .bonus_arm = -2, .value = 19, .codex_id = UINT8_MAX,
    .name = "Journal sword", .affix_tag = "Vault test"
};

static int test_profile_vault_wire(void)
{
    tod_endgame_profile prof = {0}, decoded = {0};
    uint8_t *buf = NULL, *round_trip = NULL;
    size_t len = 0, round_trip_len = 0;
    int result = 0;

    tod_endgame_profile_init(&prof, false);
    CHECK(tod_endgame_profile_begin_vault_tx(&prof, 1, true, 0, 0, &journal_sword, NULL) == 0);
    tod_endgame_profile_finish_vault_tx(&prof);
    CHECK(tod_endgame_profile_begin_vault_tx(&prof, 2, true, 2, 1, &journal_sword, NULL) == 0);
    tod_endgame_profile_finish_vault_tx(&prof);
    CHECK(tod_endgame_profile_begin_vault_tx(&prof, 2, false, 2, 3, NULL, NULL) == 0);
    CHECK(tod_endgame_profile_encode(&prof, &buf, &len) == 0);
    CHECK(tod_endgame_profile_decode(&decoded, false, buf, len) == 0);
    CHECK(decoded.clan_seq_count == 2 && decoded.stash_seq == 3);
    CHECK(decoded.clan_seqs[0].clan_id == 1 && decoded.clan_seqs[0].vault_seq == 1);
    CHECK(decoded.clan_seqs[1].clan_id == 2 && decoded.clan_seqs[1].vault_seq == 3);
    const tod_endgame_vault_tx *tx = &decoded.pending_tx;
    CHECK(tx->active && !tx->is_deposit && tx->stash_slot == 2 && tx->inv_slot == 3);
    CHECK(tx->clan_id == 2 && tx->from_seq == 2 && tx->to_seq == 3);
    CHECK(tx->item.occupied && tx->item.kind == journal_sword.kind);
    CHECK(tx->item.bonus_dmg == journal_sword.bonus_dmg && tx->item.bonus_arm == journal_sword.bonus_arm);
    CHECK(strcmp(tx->item.name, journal_sword.name) == 0);
    CHECK(tod_endgame_profile_encode(&decoded, &round_trip, &round_trip_len) == 0);
    CHECK(round_trip_len == len && memcmp(round_trip, buf, len) == 0);

    /* V5 ends with the clan sequences, the vault record and the clan journal flag. */
    enum {
        digest_offset = 16, payload_offset = 48, seq_bytes = 8,
        clan_seq_bytes = 3 * seq_bytes, clan_flag_bytes = 1,
        item_bytes = 2 + 5 * 4 + 1 + 48 + 32,
        journal_bytes = 4 + 3 * seq_bytes + item_bytes
    };
    CHECK(len >= payload_offset + 2 * clan_seq_bytes + journal_bytes + clan_flag_bytes);
    const size_t active_offset = len - clan_flag_bytes - journal_bytes;
    const size_t direction_offset = active_offset + 1;
    const size_t first_clan_seq_offset = active_offset - 2 * clan_seq_bytes;
    CHECK(buf[len - 1] == 0);
    CHECK(buf[active_offset] == 1 && buf[direction_offset] == 0);
    CHECK(buf[first_clan_seq_offset] == 1);

    /* Rehash each mutation so it reaches field validation. */
    buf[direction_offset] = 2;
    tod_sha256_bytes(buf + payload_offset, len - payload_offset, buf + digest_offset);
    CHECK(tod_endgame_profile_decode(&decoded, false, buf, len) != 0);
    buf[direction_offset] = 0;
    buf[first_clan_seq_offset] = 2;
    tod_sha256_bytes(buf + payload_offset, len - payload_offset, buf + digest_offset);
    CHECK(tod_endgame_profile_decode(&decoded, false, buf, len) != 0);

cleanup:
    free(round_trip);
    free(buf);
    tod_endgame_profile_shutdown(&decoded);
    tod_endgame_profile_shutdown(&prof);
    return result;
}

static int test_profile_pending_clan(void)
{
    enum { version_offset = 8, digest_offset = 16, payload_offset = 48 };
    tod_endgame_profile prof = {0}, decoded = {0};
    tod_game *source = calloc(1, sizeof *source), *loaded = calloc(1, sizeof *loaded);
    uint8_t *buf = NULL, *rejected = NULL, *sbuf = NULL;
    size_t len = 0, rejected_len = 0, slen = 0;
    uint64_t cid, pid = 0, pcid = 0, pnonce = 0;
    bool is_eg = false;
    int result = 0;

    CHECK(source && loaded);
    tod_endgame_profile_init(&prof, false);
    prof.profile_id = 101;
    CHECK(tod_endgame_profile_alloc_clan_id(&prof, &cid) == 0);
    const uint64_t nonce = tod_endgame_profile_clan_nonce(&prof, cid);
    CHECK(nonce != 0);
    prof.pending_clan = (tod_endgame_clan_tx){
        .active = true, .clan_id = cid, .clan_nonce = nonce, .prev_codex = 0,
        .save_path = "/tmp/save_slot.todsav"
    };
    CHECK(tod_endgame_profile_encode(&prof, &buf, &len) == 0);
    CHECK(len >= payload_offset + 1 + 2 * 8 + 4 + sizeof prof.pending_clan.save_path);
    CHECK(memcmp(buf + version_offset, (const uint8_t[]){5, 0, 0, 0}, 4) == 0);
    CHECK(tod_endgame_profile_decode(&decoded, false, buf, len) == 0);
    CHECK(decoded.pending_clan.active && decoded.pending_clan.clan_id == cid);
    CHECK(decoded.pending_clan.clan_nonce == nonce && decoded.pending_clan.prev_codex == 0);
    CHECK(memcmp(decoded.pending_clan.save_path, prof.pending_clan.save_path,
                 sizeof prof.pending_clan.save_path) == 0);

    const uint8_t nonce_delta = nonce == 1 ? 2 : 1;
    decoded.pending_clan.save_path[0] = '\0';
    CHECK(tod_endgame_profile_encode(&decoded, &rejected, &rejected_len) != 0);
    decoded.pending_clan = prof.pending_clan;
    decoded.pending_clan.clan_nonce ^= nonce_delta;
    CHECK(tod_endgame_profile_encode(&decoded, &rejected, &rejected_len) != 0);

    /* Rehash each invalid v5 record to exercise the decoder's field validation. */
    const size_t path_offset = len - sizeof prof.pending_clan.save_path;
    const size_t nonce_offset = path_offset - 4 - 8;
    memset(buf + path_offset, 0, sizeof prof.pending_clan.save_path);
    tod_sha256_bytes(buf + payload_offset, len - payload_offset, buf + digest_offset);
    CHECK(tod_endgame_profile_decode(&decoded, false, buf, len) != 0);
    memcpy(buf + path_offset, prof.pending_clan.save_path, sizeof prof.pending_clan.save_path);
    buf[nonce_offset] ^= nonce_delta;
    tod_sha256_bytes(buf + payload_offset, len - payload_offset, buf + digest_offset);
    CHECK(tod_endgame_profile_decode(&decoded, false, buf, len) != 0);

    CHECK(tod_endgame_profile_begin_vault_tx(&prof, cid, true, 0, 0,
                                            &journal_sword, NULL) != 0);
    tod_game_init_synthetic(source, 42, WIDTH, HEIGHT);
    tod_game_enable_endgame(source, TOD_DIFF_HARD, false, 42, 1, &prof, cid);
    CHECK(tod_game_save_encode(source, &sbuf, &slen) == 0);
    CHECK(tod_game_save_peek_identity(sbuf, slen, &is_eg, &pid, &pcid, &pnonce) == 0);
    CHECK(is_eg && pid == prof.profile_id && pcid == cid && pnonce == nonce);
    CHECK(slen > 0);
    sbuf[slen - 1] ^= 1;
    CHECK(tod_game_save_peek_identity(sbuf, slen, &is_eg, &pid, &pcid, &pnonce) != 0);
    sbuf[slen - 1] ^= 1;

    tod_game_init_synthetic(loaded, 42, WIDTH, HEIGHT);
    tod_game_enable_endgame(loaded, TOD_DIFF_HARD, false, 42, 1, &prof, cid);
    CHECK(prof.pending_clan.active && !loaded->profile_needs_commit);
    CHECK(tod_game_save_decode(loaded, sbuf, slen) == 0);
    CHECK(!prof.pending_clan.active && loaded->profile_needs_commit);

cleanup:
    free(sbuf);
    free(rejected);
    free(buf);
    tod_game_shutdown(loaded);
    tod_game_shutdown(source);
    free(loaded);
    free(source);
    tod_endgame_profile_shutdown(&decoded);
    tod_endgame_profile_shutdown(&prof);
    return result;
}

static int test_fallen_clan_vault_retirement(void)
{
    tod_endgame_profile prof = {0};
    uint64_t clan_id;
    int result = 0;

    tod_endgame_profile_init(&prof, true);
    CHECK(tod_endgame_profile_alloc_clan_id(&prof, &clan_id) == 0);
    CHECK(tod_endgame_profile_begin_vault_tx(&prof, clan_id, true, 0, 0,
                                            &journal_sword, NULL) == 0);
    tod_endgame_profile_finish_vault_tx(&prof);
    CHECK(prof.clan_seq_count == 1);
    CHECK(tod_endgame_profile_record_fallen(&prof, clan_id) == 0);
    CHECK(prof.clan_seq_count == 0);

cleanup:
    tod_endgame_profile_shutdown(&prof);
    return result;
}

static int test_profile_clan_seq_growth(void)
{
    enum { clan_count = 300 };
    tod_endgame_profile prof = {0}, decoded = {0};
    uint64_t clan_ids[clan_count];
    uint8_t *buf = NULL;
    size_t len = 0;
    int result = 0;

    tod_endgame_profile_init(&prof, false);
    for (size_t i = 0; i < clan_count; ++i) {
        const bool deposit = i % 2 == 0;
        CHECK(tod_endgame_profile_alloc_clan_id(&prof, &clan_ids[i]) == 0);
        CHECK(tod_endgame_profile_begin_vault_tx(&prof, clan_ids[i], deposit, 0, 0,
                                                deposit ? &journal_sword : NULL, NULL) == 0);
        tod_endgame_profile_finish_vault_tx(&prof);
    }
    CHECK(prof.clan_seq_count == clan_count);
    CHECK(tod_endgame_profile_encode(&prof, &buf, &len) == 0);
    CHECK(tod_endgame_profile_decode(&decoded, false, buf, len) == 0);
    CHECK(decoded.clan_seq_count == clan_count);
    for (size_t i = 0; i < clan_count; ++i)
        CHECK(tod_endgame_profile_clan_vault_seq(&decoded, clan_ids[i]) == i + 1);

cleanup:
    free(buf);
    tod_endgame_profile_shutdown(&decoded);
    tod_endgame_profile_shutdown(&prof);
    return result;
}

static int test_shared_vault_clans(const char *private_dir)
{
    tod_endgame_profile prof = {0};
    tod_platform_lock *lock = NULL;
    tod_game *first = calloc(1, sizeof *first), *second = calloc(1, sizeof *second);
    uint8_t *second_buf = NULL;
    size_t second_len = 0;
    uint64_t first_id, second_id;
    char profile_path[PATH_CAP] = "", lock_path[PATH_CAP] = "";
    int result = 0;

    CHECK(first && second);
    CHECK(make_path(profile_path, private_dir, "endgame_softcore.todprof"));
    CHECK(make_path(lock_path, private_dir, "endgame_softcore.lock"));
    CHECK(tod_endgame_profile_open_and_load(private_dir, false, &prof, &lock) == 0);
    CHECK(tod_endgame_profile_alloc_clan_id(&prof, &first_id) == 0 && first_id == 1);
    CHECK(tod_endgame_profile_alloc_clan_id(&prof, &second_id) == 0 && second_id == 2);
    tod_game_init_synthetic(first, 42, WIDTH, HEIGHT);
    tod_game_init_synthetic(second, 43, WIDTH, HEIGHT);
    tod_game_enable_endgame(first, TOD_DIFF_HARD, false, 42, 1, &prof, first_id);
    tod_game_enable_endgame(second, TOD_DIFF_HARD, false, 43, 1, &prof, second_id);
    tod_game_item_from_record(&journal_sword, &first->inv[0]);
    tod_game_item_from_record(&journal_sword, &second->inv[0]);
    CHECK(second->vault_seq == 0 && tod_game_save_encode(second, &second_buf, &second_len) == 0);

    tod_game_cmd cmd = idle;
    cmd.inv_to_stash_idx = 1;
    tod_game_tick(first, &cmd);
    CHECK(first->vault_seq == 1 && prof.stash_seq == 1 && prof.pending_tx.active);
    CHECK(!first->inv[0].occupied && prof.stash[0].occupied && !prof.stash[1].occupied);

    tod_game_tick(second, &cmd);
    CHECK(second->vault_seq == 0 && second->inv[0].occupied);
    CHECK(prof.stash_seq == 1 && prof.pending_tx.active && prof.pending_tx.clan_id == first_id);
    CHECK(prof.stash[0].occupied && strcmp(prof.stash[0].name, journal_sword.name) == 0);
    for (size_t i = 1; i < TOD_ENDGAME_STASH_MAX; ++i)
        CHECK(!prof.stash[i].occupied);

    tod_endgame_profile_finish_vault_tx(&prof);
    CHECK(tod_endgame_profile_commit(private_dir, false, &prof) == 0);
    CHECK(tod_endgame_profile_clan_vault_seq(&prof, first_id) == 1);
    CHECK(tod_game_save_decode(second, second_buf, second_len) == 0);
    CHECK(second->clan_id == 2 && second->vault_seq == 0 && !second->profile_needs_commit);
    CHECK(tod_endgame_profile_clan_vault_seq(&prof, second_id) == 0);

    tod_game_tick(second, &cmd);
    CHECK(second->vault_seq == 2 && prof.stash_seq == 2 && prof.stash[1].occupied);
    CHECK(!second->inv[0].occupied && prof.pending_tx.clan_id == second_id);
    tod_endgame_profile_finish_vault_tx(&prof);

cleanup:
    free(second_buf);
    tod_game_shutdown(first);
    tod_game_shutdown(second);
    tod_endgame_profile_shutdown(&prof);
    free(first);
    free(second);
    tod_platform_lock_release(lock);
    result |= remove_file(profile_path);
    result |= remove_file(lock_path);
    return result;
}

static int test_vault_recovery(bool deposit)
{
    tod_endgame_profile prof = {0}, rec_prof = {0};
    tod_game *source = calloc(1, sizeof *source), *loaded = calloc(1, sizeof *loaded);
    uint8_t *pre_buf = NULL, *post_buf = NULL, *profile_buf = NULL;
    size_t pre_len = 0, post_len = 0, profile_len = 0;
    uint64_t clan_id;
    int result = 0;

    CHECK(source && loaded);
    tod_endgame_profile_init(&prof, false);
    CHECK(tod_endgame_profile_alloc_clan_id(&prof, &clan_id) == 0);
    if (!deposit) {
        CHECK(tod_endgame_profile_begin_vault_tx(&prof, clan_id, true, 0, 0,
                                                &journal_sword, NULL) == 0);
        tod_endgame_profile_finish_vault_tx(&prof);
    }
    tod_game_init_synthetic(source, 42, WIDTH, HEIGHT);
    tod_game_enable_endgame(source, TOD_DIFF_HARD, false, 42, 1, &prof, clan_id);
    memset(source->inv, 0, sizeof source->inv);
    if (deposit)
        tod_game_item_from_record(&journal_sword, &source->inv[0]);
    const uint64_t from_seq = deposit ? 0 : 1;
    CHECK(source->vault_seq == from_seq && tod_game_save_encode(source, &pre_buf, &pre_len) == 0);

    tod_game_cmd cmd = idle;
    if (deposit)
        cmd.inv_to_stash_idx = 1;
    else
        cmd.stash_transfer_idx = 1;
    tod_game_tick(source, &cmd);
    const uint64_t to_seq = from_seq + 1;
    CHECK(prof.pending_tx.active && prof.pending_tx.is_deposit == deposit);
    CHECK(prof.pending_tx.from_seq == from_seq && prof.pending_tx.to_seq == to_seq);
    CHECK(source->vault_seq == to_seq && prof.stash_seq == to_seq);
    CHECK(prof.stash[0].occupied == deposit && source->inv[0].occupied != deposit);
    CHECK(tod_endgame_profile_encode(&prof, &profile_buf, &profile_len) == 0);
    CHECK(tod_game_save_encode(source, &post_buf, &post_len) == 0);

    /* Phase 1->2 crash: load the save from before the transfer. */
    CHECK(tod_endgame_profile_decode(&rec_prof, false, profile_buf, profile_len) == 0);
    tod_game_init_synthetic(loaded, 42, WIDTH, HEIGHT);
    tod_game_enable_endgame(loaded, TOD_DIFF_HARD, false, 42, 1, &rec_prof, 0);
    CHECK(tod_game_save_decode(loaded, pre_buf, pre_len) == 0);
    CHECK(loaded->clan_id == clan_id && loaded->vault_seq == from_seq && loaded->profile_needs_commit);
    CHECK(tod_endgame_profile_clan_vault_seq(&rec_prof, clan_id) == from_seq);
    CHECK(!rec_prof.pending_tx.active && rec_prof.stash_seq == to_seq);
    CHECK(rec_prof.stash[0].occupied != deposit && loaded->inv[0].occupied == deposit);
    CHECK(strcmp(deposit ? loaded->inv[0].name : rec_prof.stash[0].name, journal_sword.name) == 0);
    CHECK((deposit ? loaded->inv[0].bonus_dmg : rec_prof.stash[0].bonus_dmg) == journal_sword.bonus_dmg);
    for (size_t i = 1; i < TOD_GAME_INV_MAX; ++i)
        CHECK(!loaded->inv[i].occupied);
    for (size_t i = 1; i < TOD_ENDGAME_STASH_MAX; ++i)
        CHECK(!rec_prof.stash[i].occupied);

    /* Phase 2->3 crash: reload the same journal with the updated save. */
    tod_game_shutdown(loaded);
    CHECK(tod_endgame_profile_decode(&rec_prof, false, profile_buf, profile_len) == 0);
    tod_game_init_synthetic(loaded, 42, WIDTH, HEIGHT);
    tod_game_enable_endgame(loaded, TOD_DIFF_HARD, false, 42, 1, &rec_prof, 0);
    CHECK(tod_game_save_decode(loaded, post_buf, post_len) == 0);
    CHECK(loaded->clan_id == clan_id && loaded->vault_seq == to_seq && loaded->profile_needs_commit);
    CHECK(tod_endgame_profile_clan_vault_seq(&rec_prof, clan_id) == to_seq);
    CHECK(!rec_prof.pending_tx.active && rec_prof.stash_seq == to_seq);
    CHECK(rec_prof.stash[0].occupied == deposit && loaded->inv[0].occupied != deposit);
    CHECK(strcmp(deposit ? rec_prof.stash[0].name : loaded->inv[0].name, journal_sword.name) == 0);
    CHECK((deposit ? rec_prof.stash[0].bonus_dmg : loaded->inv[0].bonus_dmg) == journal_sword.bonus_dmg);

cleanup:
    free(profile_buf);
    free(post_buf);
    free(pre_buf);
    tod_game_shutdown(source);
    tod_game_shutdown(loaded);
    tod_endgame_profile_shutdown(&rec_prof);
    tod_endgame_profile_shutdown(&prof);
    free(source);
    free(loaded);
    return result;
}

static int test_save_profile_binding(void)
{
    tod_endgame_profile profile_a = {0}, unallocated_a = {0};
    tod_endgame_profile fresh_b = {0}, profile_b = {0};
    uint64_t clan_id, clan_b;
    tod_game *source = calloc(1, sizeof *source);
    tod_game *loaded = calloc(1, sizeof *loaded);
    uint8_t *bound_buf = NULL, *unbound_buf = NULL;
    size_t bound_len = 0, unbound_len = 0;
    int result = 0;

    CHECK(source && loaded);
    tod_endgame_profile_init(&profile_a, false);
    profile_a.profile_id = 101;
    CHECK(tod_endgame_profile_alloc_clan_id(&profile_a, &clan_id) == 0 && clan_id == 1);
    CHECK(tod_endgame_profile_clone(&unallocated_a, &profile_a) == 0);
    unallocated_a.next_clan_id = 1;

    tod_endgame_profile_init(&fresh_b, false);
    fresh_b.profile_id = 202;
    CHECK(fresh_b.next_clan_id == 1);
    CHECK(tod_endgame_profile_clone(&profile_b, &fresh_b) == 0);
    CHECK(tod_endgame_profile_alloc_clan_id(&profile_b, &clan_b) == 0 && clan_b == clan_id);
    CHECK(profile_b.next_clan_id == 2);

    tod_game_init_synthetic(source, 42, WIDTH, HEIGHT);
    tod_game_enable_endgame(source, TOD_DIFF_HARD, false, 42, 1, &profile_a, clan_id);
    CHECK(tod_game_save_encode(source, &bound_buf, &bound_len) == 0);
    tod_game_init_synthetic(loaded, 42, WIDTH, HEIGHT);
    tod_game_enable_endgame(loaded, TOD_DIFF_HARD, false, 42, 1, &profile_a, clan_id);
    CHECK(tod_game_save_decode(loaded, bound_buf, bound_len) == 0);

    const struct {
        tod_endgame_profile *profile;
        uint64_t clan_id;
    } rejected[] = {{&fresh_b, 0}, {&profile_b, clan_b}, {&unallocated_a, 0}};
    for (size_t i = 0; i < sizeof rejected / sizeof rejected[0]; ++i) {
        tod_endgame_profile *prof = rejected[i].profile;
        tod_game_shutdown(loaded);
        tod_game_init_synthetic(loaded, 42, WIDTH, HEIGHT);
        tod_game_enable_endgame(loaded, TOD_DIFF_HARD, false, 42, 1, prof, rejected[i].clan_id);
        if (tod_game_save_decode(loaded, bound_buf, bound_len) == 0) {
            fprintf(stderr, "%s: accepted bound save with profile %llu and next clan %llu\n",
                    __func__, (unsigned long long)prof->profile_id,
                    (unsigned long long)prof->next_clan_id);
            result = 1;
            goto cleanup;
        }
    }

    tod_game_shutdown(loaded);
    tod_game_init_synthetic(loaded, 42, WIDTH, HEIGHT);
    tod_game_enable_endgame(loaded, TOD_DIFF_HARD, false, 42, 1, NULL, clan_id);
    CHECK(loaded->profile_id == 0);
    CHECK(tod_game_save_encode(loaded, &unbound_buf, &unbound_len) == 0);
    CHECK(tod_game_save_decode(loaded, unbound_buf, unbound_len) == 0);
    CHECK(tod_game_save_decode(loaded, bound_buf, bound_len) != 0);
    CHECK(tod_game_save_decode(source, unbound_buf, unbound_len) != 0);

cleanup:
    tod_game_shutdown(loaded);
    tod_game_shutdown(source);
    tod_endgame_profile_shutdown(&profile_b);
    tod_endgame_profile_shutdown(&fresh_b);
    tod_endgame_profile_shutdown(&unallocated_a);
    tod_endgame_profile_shutdown(&profile_a);
    free(loaded);
    free(source);
    free(unbound_buf);
    free(bound_buf);
    return result;
}

static int test_change_level_rollback(void)
{
    tod_game *eg = calloc(1, sizeof *eg);
    int result = 0;

    CHECK(tod_game_change_level(NULL, "X", NULL) == -1);
    CHECK(eg);
    tod_game_init_synthetic(eg, 777, WIDTH, HEIGHT);
    tod_game_enable_endgame(eg, TOD_DIFF_HARD, false, 777, 1, NULL, 0);
    eg->in_procedural_dungeon = true;
    eg->dungeon_depth = 2;
    strcpy(eg->return_level, "Citadel1_Outside");

    CHECK(tod_game_change_level(eg, "NonExistentLevel", NULL) != 0);
    CHECK(eg->in_procedural_dungeon);
    CHECK(eg->dungeon_depth == 2);
    CHECK(strcmp(eg->return_level, "Citadel1_Outside") == 0);

cleanup:
    tod_game_shutdown(eg);
    free(eg);
    return result;
}

static int test_dungeons_and_saves(tod_game *eg, tod_game *base)
{
    uint8_t *eg_buf = NULL, *base_buf = NULL, *rt_buf = NULL;
    size_t eg_len = 0, base_len = 0, rt_len = 0;
    tod_game *eg2 = NULL;
    const uint64_t clan_id = eg->clan_id;
    int result = 0;

    const int32_t scaled = tod_endgame_scale_stat(100, UINT32_MAX, TOD_DIFF_HARD, true);
    CHECK(scaled > 100 && scaled <= 1000000);
    CHECK(!base->endgame_enabled && base->entrance_count == 0 && base->prop_count == 0);
    CHECK(eg->endgame_enabled && eg->entrance_count >= 3);
    CHECK(has_prop(eg, TOD_PROP_CUBE_ALTAR, "Cube Altar"));
    CHECK(has_prop(eg, TOD_PROP_HEAL_SHRINE, "Healing Shrine"));
    CHECK(has_prop(eg, TOD_PROP_CHEST, "Relic Chest"));

    CHECK(tod_game_save_encode(eg, &eg_buf, &eg_len) == 0);
    CHECK(tod_game_save_decode(base, eg_buf, eg_len) != 0);
    CHECK(tod_game_save_encode(base, &base_buf, &base_len) == 0);
    CHECK(tod_game_save_decode(eg, base_buf, base_len) != 0);

    const tod_endgame_prop *chest = find_chest(eg);
    CHECK(chest && !chest->used);
    size_t free_loot_slots = 0;
    for (size_t i = 0; i < TOD_GAME_MAX_LOOT; ++i)
        free_loot_slots += !eg->loot[i].active;
    CHECK(free_loot_slots >= 2);
    eg->party[0].x = (int64_t)chest->x * FP;
    eg->party[0].y = (int64_t)chest->y * FP;
    tod_game_cmd cmd = idle;
    cmd.interact_pressed = true;
    tod_game_tick(eg, &cmd);
    CHECK(chest->used);

    CHECK(enter(eg, TOD_ENTRANCE_CAVE) == 0);
    CHECK(eg->in_procedural_dungeon && eg->dungeon_depth == 1);
    bool boss_found = false;
    for (size_t i = 0; i < eg->actor_count; ++i) {
        if (eg->actors[i].active && eg->actors[i].elite_tier == 2) {
            boss_found = true;
            break;
        }
    }
    CHECK(boss_found);
    CHECK(find_entrance(eg, TOD_ENTRANCE_RETURN));
    CHECK(find_entrance(eg, TOD_ENTRANCE_DEEP_STAIRS));
    CHECK(enter(eg, TOD_ENTRANCE_DEEP_STAIRS) == 0);
    CHECK(eg->dungeon_depth == 2);
    CHECK(enter(eg, TOD_ENTRANCE_RETURN) == 0);
    CHECK(!eg->in_procedural_dungeon);
    chest = find_chest(eg);
    CHECK(chest && chest->used);

    free(eg_buf);
    eg_buf = NULL;
    CHECK(tod_game_save_encode(eg, &eg_buf, &eg_len) == 0);
    eg2 = calloc(1, sizeof *eg2);
    CHECK(eg2);
    tod_game_init_synthetic(eg2, 777, WIDTH, HEIGHT);
    tod_game_enable_endgame(eg2, TOD_DIFF_HARD, false, 777, 1, eg->profile, eg->clan_id);
    CHECK(tod_game_save_decode(eg2, eg_buf, eg_len) == 0);
    CHECK(!eg2->in_procedural_dungeon);
    chest = find_chest(eg2);
    CHECK(chest && chest->used);
    CHECK(enter(eg2, TOD_ENTRANCE_CAVE) == 0);
    CHECK(eg2->in_procedural_dungeon);
    CHECK(enter(eg2, TOD_ENTRANCE_RETURN) == 0);
    CHECK(!eg2->in_procedural_dungeon);
    chest = find_chest(eg2);
    CHECK(chest && chest->used);

    const uint32_t tz0 = eg->terror_zone_idx;
    for (int tick = 0; tick < TOD_ENDGAME_TERROR_PERIOD_TICKS; ++tick)
        tod_game_tick(eg, &idle);
    CHECK(eg->terror_zone_idx == tz0 + 1);

    CHECK(enter(eg, TOD_ENTRANCE_CAVE) == 0);
    CHECK(tod_game_save_encode(eg, &rt_buf, &rt_len) == 0);
    CHECK(tod_game_save_decode(eg2, rt_buf, rt_len) == 0);
    CHECK(tod_game_digest(eg2) == tod_game_digest(eg));

    tod_game_reset_world(eg);
    chest = find_chest(eg);
    CHECK(chest && !chest->used);
    CHECK(eg->terror_zone_idx == tz0 + 2 && !eg->in_procedural_dungeon);
    CHECK(eg->clan_id == clan_id);

cleanup:
    tod_game_shutdown(eg2);
    free(eg2);
    free(rt_buf);
    free(base_buf);
    free(eg_buf);
    return result;
}

static int test_orphan_hardcore_save(void)
{
    tod_endgame_profile orig = {0}, orphan = {0};
    tod_game *source = calloc(1, sizeof *source);
    tod_game *loaded = calloc(1, sizeof *loaded);
    uint8_t *orphan_buf = NULL, *valid_buf = NULL;
    size_t orphan_len = 0, valid_len = 0;
    uint64_t c1, c2;
    int result = 0;

    CHECK(source && loaded);
    tod_endgame_profile_init(&orig, true);
    CHECK(tod_endgame_profile_clone(&orphan, &orig) == 0);
    CHECK(tod_endgame_profile_alloc_clan_id(&orphan, &c1) == 0);
    const uint64_t nonce1 = tod_endgame_profile_clan_nonce(&orphan, c1);
    CHECK(nonce1 != 0);
    tod_game_init_synthetic(source, 42, WIDTH, HEIGHT);
    tod_game_enable_endgame(source, TOD_DIFF_HARD, true, 42, 1, &orphan, c1);
    CHECK(tod_game_save_encode(source, &orphan_buf, &orphan_len) == 0);

    CHECK(orig.living_hardcore_clans == 0);
    tod_game_init_synthetic(loaded, 42, WIDTH, HEIGHT);
    tod_game_enable_endgame(loaded, TOD_DIFF_HARD, true, 42, 1, &orig, 0);
    CHECK(tod_game_save_decode(loaded, orphan_buf, orphan_len) != 0);

    CHECK(tod_endgame_profile_alloc_clan_id(&orig, &c2) == 0 && c2 == c1);
    const uint64_t nonce2 = tod_endgame_profile_clan_nonce(&orig, c2);
    CHECK(nonce2 != 0 && nonce2 != nonce1 && orig.living_hardcore_clans == 1);
    tod_game_shutdown(source);
    tod_game_init_synthetic(source, 42, WIDTH, HEIGHT);
    tod_game_enable_endgame(source, TOD_DIFF_HARD, true, 42, 1, &orig, c2);
    CHECK(tod_game_save_encode(source, &valid_buf, &valid_len) == 0);

    tod_game_shutdown(loaded);
    tod_game_init_synthetic(loaded, 42, WIDTH, HEIGHT);
    tod_game_enable_endgame(loaded, TOD_DIFF_HARD, true, 42, 1, &orig, 0);
    CHECK(tod_game_save_decode(loaded, orphan_buf, orphan_len) != 0);
    CHECK(tod_game_save_decode(loaded, valid_buf, valid_len) == 0);
    CHECK(loaded->clan_id == c2 && loaded->clan_nonce == nonce2);

cleanup:
    tod_game_shutdown(loaded);
    tod_game_shutdown(source);
    tod_endgame_profile_shutdown(&orphan);
    tod_endgame_profile_shutdown(&orig);
    free(loaded);
    free(source);
    free(valid_buf);
    free(orphan_buf);
    return result;
}

static int test_hardcore_and_render(void)
{
    tod_endgame_profile hc_prof = {0}, living_prof = {0};
    const uint64_t cid = TOD_ENDGAME_FALLEN_MAX;
    tod_game *hc = NULL, *hc2 = NULL;
    uint8_t *hc_buf = NULL, *invalid_buf = NULL;
    size_t hc_len = 0, invalid_len = 0;
    tod_world_view wv = {0};
    tod_canvas canvas = {0};
    int result = 0;

    tod_endgame_profile_init(&hc_prof, true);
    hc_prof.fallen_count = TOD_ENDGAME_FALLEN_MAX - 1;
    for (uint32_t i = 0; i < hc_prof.fallen_count; ++i)
        hc_prof.fallen_clans[i] = (uint64_t)i + 1;
    hc_prof.living_hardcore_clans = 1;
    hc_prof.next_clan_id = cid + 1;
    hc_prof.stash_seq = 6;
    CHECK(tod_endgame_profile_begin_vault_tx(&hc_prof, cid, true, 0, 0,
                                            &journal_sword, NULL) == 0);
    tod_endgame_profile_finish_vault_tx(&hc_prof);
    hc = calloc(1, sizeof *hc);
    hc2 = calloc(1, sizeof *hc2);
    CHECK(hc && hc2);
    tod_game_init_synthetic(hc, 55, WIDTH, HEIGHT);
    tod_game_enable_endgame(hc, TOD_DIFF_HARD, true, 55, 1, &hc_prof, cid);
    tod_game_init_synthetic(hc2, 56, WIDTH, HEIGHT);
    tod_game_enable_endgame(hc2, TOD_DIFF_HARD, true, 56, 1, &hc_prof, 0);
    CHECK(hc2->clan_id == 0);
    hc2->vault_seq = 0;

    hc->clan_id = 0;
    CHECK(tod_game_save_encode(hc, &invalid_buf, &invalid_len) == 0);
    CHECK(tod_game_save_decode(hc2, invalid_buf, invalid_len) != 0);
    free(invalid_buf);
    invalid_buf = NULL;

    hc->clan_id = cid;
    hc->hardcore_dead = true;
    CHECK(!tod_endgame_profile_is_fallen(&hc_prof, cid));
    CHECK(tod_game_save_encode(hc, &invalid_buf, &invalid_len) == 0);
    CHECK(tod_game_save_decode(hc2, invalid_buf, invalid_len) != 0);

    hc->hardcore_dead = false;
    CHECK(tod_game_save_encode(hc, &hc_buf, &hc_len) == 0);
    CHECK(tod_game_save_decode(hc2, hc_buf, hc_len) == 0);
    CHECK(!hc2->hardcore_dead && hc2->clan_id == cid && hc2->vault_seq == hc_prof.stash_seq);
    CHECK(hc2->vault_seq == tod_endgame_profile_clan_vault_seq(&hc_prof, cid));
    CHECK(hc_prof.fallen_count == TOD_ENDGAME_FALLEN_MAX - 1 &&
          hc_prof.living_hardcore_clans == 1 && hc_prof.next_clan_id == cid + 1);
    CHECK(tod_endgame_profile_clone(&living_prof, &hc_prof) == 0);

    CHECK(hc->actor_count > 1);
    tod_game_actor *hostile = &hc->actors[1];
    hostile->x = hc->party[0].x + 20 * FP;
    hostile->y = hc->party[0].y;
    hostile->active = hostile->alive = hostile->hostile = true;
    hostile->dmg_min = 500;
    hostile->dmg_max = 500;
    hc->party[0].hp = 1;
    for (size_t i = 1; i < TOD_GAME_PARTY; ++i) {
        hc->party[i].alive = false;
        hc->party[i].hp = 0;
    }
    for (int tick = 0; tick < 40 && !hc->hardcore_dead; ++tick)
        tod_game_tick(hc, &idle);
    CHECK(hc->hardcore_dead && tod_endgame_profile_is_fallen(&hc_prof, cid));

    hc->profile = &living_prof;
    CHECK(tod_game_save_decode(hc, hc_buf, hc_len) != 0);
    hc->profile = &hc_prof;
    hc2->profile = NULL;
    CHECK(tod_game_save_decode(hc2, hc_buf, hc_len) != 0);
    hc2->profile = &hc_prof;
    CHECK(tod_game_save_decode(hc2, hc_buf, hc_len) != 0);

    CHECK(tod_world_view_init(&wv, NULL) == 0 && tod_canvas_init(&canvas, WIDTH, HEIGHT) == 0);
    const uint8_t background[] = {14, 16, 22, 255};
    bool *const panels[] = {&wv.show_cube, &wv.show_codex, &wv.show_stash};
    const size_t minimum_pixels[] = {5000, 0, 0};
    for (size_t i = 0; i < sizeof panels / sizeof panels[0]; ++i) {
        *panels[i] = true;
        tod_world_view_render(&wv, &canvas, hc2);
        size_t pixels = 0;
        for (int32_t y = 0; y < canvas.h; ++y) {
            const uint8_t *row = canvas.rgba + (size_t)y * canvas.stride;
            for (int32_t x = 0; x < canvas.w; ++x) {
                if (memcmp(row + (size_t)x * sizeof background, background, sizeof background) != 0)
                    ++pixels;
            }
        }
        CHECK(pixels > minimum_pixels[i]);
        *panels[i] = false;
    }

cleanup:
    tod_world_view_shutdown(&wv);
    tod_canvas_free(&canvas);
    free(invalid_buf);
    free(hc_buf);
    tod_game_shutdown(hc);
    tod_game_shutdown(hc2);
    tod_endgame_profile_shutdown(&living_prof);
    tod_endgame_profile_shutdown(&hc_prof);
    free(hc);
    free(hc2);
    return result;
}

int main(void)
{
    const char *dirs[] = {TOD_TEST_TMP_DIR};
    const char suffix[] = "/smoke.todsav";
    char private_dir[PATH_CAP];
    tod_endgame_profile prof = {0};
    uint64_t clan_id;
    tod_game *base = NULL, *eg = NULL;
    int result = 0;

    tod_platform_reserved_file *rf = tod_platform_reserve_temp(dirs, 1, "test_eg");
    CHECK(rf);
    const char *path = tod_platform_reserved_path(rf);
    CHECK(path);
    const size_t path_len = strlen(path);
    CHECK(path_len > sizeof suffix - 1);
    const size_t dir_len = path_len - (sizeof suffix - 1);
    CHECK(dir_len < sizeof private_dir && strcmp(path + dir_len, suffix) == 0);
    memcpy(private_dir, path, dir_len);
    private_dir[dir_len] = '\0';

    CHECK(test_mod_overlay(private_dir) == 0);
    CHECK(test_profile_and_locks(private_dir) == 0);
    CHECK(test_profile_vault_wire() == 0);
    CHECK(test_profile_pending_clan() == 0);
    CHECK(test_fallen_clan_vault_retirement() == 0);
    CHECK(test_profile_clan_seq_growth() == 0);
    CHECK(test_shared_vault_clans(private_dir) == 0);
    CHECK(test_vault_recovery(true) == 0);
    CHECK(test_vault_recovery(false) == 0);
    CHECK(test_save_profile_binding() == 0);
    CHECK(test_coop_living_owner() == 0);
    CHECK(test_coop_camera_succession() == 0);
    CHECK(test_coop_equip_target() == 0);
    CHECK(test_change_level_rollback() == 0);

    tod_endgame_profile_init(&prof, false);
    CHECK(tod_endgame_profile_alloc_clan_id(&prof, &clan_id) == 0);
    base = calloc(1, sizeof *base);
    eg = calloc(1, sizeof *eg);
    CHECK(base && eg);
    tod_game_init_synthetic(base, 42, WIDTH, HEIGHT);
    tod_game_init_synthetic(eg, 777, WIDTH, HEIGHT);
    tod_game_enable_endgame(eg, TOD_DIFF_HARD, false, 777, 1, &prof, clan_id);
    CHECK(test_dungeons_and_saves(eg, base) == 0);
    CHECK(test_coop(eg) == 0);
    CHECK(test_dual_stat_uniques() == 0);
    CHECK(test_cube_and_vault(eg, private_dir) == 0);
    CHECK(test_orphan_hardcore_save() == 0);
    CHECK(test_hardcore_and_render() == 0);

cleanup:
    tod_game_shutdown(eg);
    tod_game_shutdown(base);
    tod_endgame_profile_shutdown(&prof);
    free(eg);
    free(base);
    if (rf && tod_platform_reserved_cleanup(rf) != 0)
        result = 1;
    return result;
}
