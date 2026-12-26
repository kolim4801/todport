/* SPDX-License-Identifier: GPL-3.0-or-later */
#if !defined(__APPLE__)
#define _POSIX_C_SOURCE 200112L /* setenv under -std=c11 */
#endif
#ifdef __APPLE__
#ifndef _DARWIN_C_SOURCE
#define _DARWIN_C_SOURCE
#endif
#endif
#include "core/core.h"
#include "core/sha256.h"
#include "platform/platform.h"
#include "render/render.h"
#include "render/world_view.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <inttypes.h>

#define CHECK(expr) do {                                                      \
    if (!(expr)) {                                                            \
        fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #expr);               \
        goto cleanup;                                                         \
    }                                                                         \
} while (0)

enum { FP = 65536 };

static const tod_game_cmd idle = {
    .select_hero = -1, .equip_inv_idx = -1, .teleport_gate_idx = -1
};

static size_t count_changed(const tod_canvas *c, const uint8_t background[4])
{
    size_t count = 0;
    for (int32_t y = 0; y < c->h; ++y) {
        const uint8_t *pixel = c->rgba + (size_t)y * c->stride;
        for (int32_t x = 0; x < c->w; ++x, pixel += 4)
            count += memcmp(pixel, background, 4) != 0;
    }
    return count;
}

static int test_render(const tod_game *g)
{
    int result = 1;
    tod_canvas c = {0};
    tod_world_view *wv = calloc(1, sizeof *wv);
    tod_window win = {0};
    tod_presenter pres = {0};
    bool window_ready = false;
    uint8_t *back = NULL;
    tod_game *portal_game = NULL;
    uint8_t dummy_ui = 0;
    const uint8_t background[] = {14, 16, 22, 255};

    CHECK(wv != NULL);
    CHECK(tod_canvas_init(&c, 640, 480) == 0);
    CHECK(tod_world_view_init(wv, NULL) == 0);

    tod_canvas_clear(&c, background[0], background[1], background[2], background[3]);
    CHECK(count_changed(&c, background) == 0);
    CHECK(tod_font_measure_text(&wv->font, "Archer", 1) > 0);
    tod_font_draw_text(&c, &wv->font, 10, 10, "Archer",
                       255, 255, 255, 255, 1, false);
    CHECK(count_changed(&c, background) > 0);

    tod_world_view_render(wv, &c, g);
    CHECK(tod_world_view_hud_hit_hero(g, 640, 480, 10, 440) == 0);
    CHECK(tod_world_view_hud_hit_hero(g, 640, 480, 600, 440) == 3);
    CHECK(tod_world_view_hud_hit_hero(g, 640, 480, 100, 100) == -1);
    CHECK(tod_world_view_hud_hit(wv, g, 640, 480, 10, 440) == TOD_WV_HUD_HERO_0);
    CHECK(tod_world_view_hud_hit(wv, g, 640, 480, 100, 100) == TOD_WV_HUD_NONE);
    {
        int row = -1;
        CHECK(tod_world_view_modal_hit(wv, g, 640, 480, 100, 100, &row) == TOD_WV_MOD_NONE);
        wv->show_stats = true;
        wv->show_taskbar = true;
        tod_world_view_render(wv, &c, g);
        wv->show_stats = false;
        wv->show_inv = true;
        tod_world_view_render(wv, &c, g);
        CHECK(tod_world_view_modal_hit(wv, g, 640, 480, 200, 200, &row) == TOD_WV_MOD_ROW);
        wv->show_inv = false;
        wv->show_taskbar = false;
        tod_world_view_render(wv, &c, g);
    }
    CHECK(count_changed(&c, background) > 20000);

    {
        int row = -1;
        int32_t step = wv->font.glyph_h + 3;
        int32_t height = (TOD_GAME_INV_MAX / 2 + 3) * step + 8;
        int32_t top = height < 480 ? (480 - height) / 2 : 0;
        wv->ui.loaded = true;
        wv->show_inv = true;
        CHECK(wv->ui.inv_bg.rgba == NULL);
        CHECK(tod_world_view_modal_hit(wv, g, 800, 600, 120,
                                      top + 2 * step + 4, &row) == TOD_WV_MOD_ROW);
        CHECK(row == 0);
        CHECK(tod_world_view_modal_hit(wv, g, 800, 600, 120,
                                      top - 1, &row) == TOD_WV_MOD_NONE);
        wv->show_inv = false;

        portal_game = malloc(sizeof *portal_game);
        CHECK(portal_game != NULL);
        *portal_game = *g;
        wv->show_stats = true;
        wv->inv_target_hero = 0;
        portal_game->party[0].stat_points = 1;
        {
            const tod_game_hero *hero = &portal_game->party[0];
            const char *names[] = {"STR", "DEX", "VIT", "CHA", "KI"};
            int32_t values[] = {hero->str, hero->dex, hero->vit, hero->charisma, hero->max_ki};
            int32_t stats_top = (480 - (13 * step + 8)) / 2;
            int32_t width = tod_font_measure_text(&wv->font, "[+]", 1);
            for (int i = 0; i < 5; ++i) {
                char prefix[64];
                snprintf(prefix, sizeof prefix, "%s: %" PRId32 " ", names[i], values[i]);
                int32_t x = 110 + 8 + tod_font_measure_text(&wv->font, prefix, 1);
                int32_t y = stats_top + (4 + i) * step + 4;
                CHECK(tod_world_view_modal_hit(wv, portal_game, 800, 600, x, y, &row) == TOD_WV_MOD_OPT_INC);
                CHECK(row == i + 1);
                CHECK(tod_world_view_modal_hit(wv, portal_game, 800, 600, x - 1, y, &row) == TOD_WV_MOD_BG);
                CHECK(tod_world_view_modal_hit(wv, portal_game, 800, 600, x + width, y, &row) == TOD_WV_MOD_BG);
                CHECK(tod_world_view_modal_hit(wv, portal_game, 800, 600, 450, y, &row) == TOD_WV_MOD_BG);
            }
        }
        wv->ui.stats_bg.rgba = &dummy_ui;
        wv->ui.btn_cancel_r.rgba = &dummy_ui;
        wv->inv_target_hero = 0;
        portal_game->party[0].stat_points = 1;
        {
            const int ys[] = {140, 197, 254, 303};
            const int rows[] = {1, 2, 3, 5};
            for (size_t i = 0; i < sizeof ys / sizeof ys[0]; ++i) {
                CHECK(tod_world_view_modal_hit(wv, portal_game, 800, 600, 142, ys[i], &row) == TOD_WV_MOD_OPT_INC);
                CHECK(row == rows[i]);
            }
            char prefix[64];
            snprintf(prefix, sizeof prefix, "CHA: %" PRId32 " ", portal_game->party[0].charisma);
            int x = 100 + tod_font_measure_text(&wv->font, prefix, 1);
            CHECK(tod_world_view_modal_hit(wv, portal_game, 800, 600, x, 330, &row) == TOD_WV_MOD_OPT_INC);
            CHECK(row == 4);
            portal_game->party[0].stat_points = 0;
            CHECK(tod_world_view_modal_hit(wv, portal_game, 800, 600, x, 330, &row) == TOD_WV_MOD_BG);
            CHECK(row == -1);
        }
        wv->show_stats = false;
        wv->ui.stats_bg.rgba = NULL;
        wv->ui.btn_cancel_r.rgba = NULL;

        *portal_game = *g;
        portal_game->gate_count = 7;
        wv->show_portals = true;
        CHECK(wv->ui.teleport_bg.rgba == NULL);
        CHECK(!tod_world_view_orig_modal_ready(wv, 800, 600));
        wv->ui.teleport_bg.rgba = &dummy_ui;
        wv->ui.btn_cancel_r.rgba = &dummy_ui;
        CHECK(tod_world_view_orig_modal_ready(wv, 800, 600));
        CHECK(tod_world_view_modal_hit(wv, portal_game, 800, 600,
                                      400 + 13 + 62 + 10, 443 + 10, &row) == TOD_WV_MOD_PORTAL_TAB);
        CHECK(row == 1);
        CHECK(tod_world_view_modal_hit(wv, portal_game, 800, 600,
                                      400 + 13 + 2 * 62 + 10, 443 + 10, &row) == TOD_WV_MOD_BG);
        wv->portal_page = 1;
        for (int slot = 0; slot < 2; ++slot) {
            CHECK(tod_world_view_modal_hit(wv, portal_game, 800, 600,
                                          417, 21 + slot * 83 + 10, &row) == TOD_WV_MOD_ROW);
            CHECK(row == 5 + slot);
        }
        CHECK(tod_world_view_modal_hit(wv, portal_game, 800, 600,
                                      417, 21 + 2 * 83 + 10, &row) == TOD_WV_MOD_BG);
        portal_game->gate_count = TOD_GAME_MAX_GATES;
        for (int gate = 0; gate < TOD_GAME_MAX_GATES; ++gate) {
            int page = gate / 5;
            CHECK(tod_world_view_modal_hit(wv, portal_game, 800, 600,
                                          400 + 13 + page * 62 + 10, 443 + 10,
                                          &row) == TOD_WV_MOD_PORTAL_TAB);
            CHECK(row == page);
            wv->portal_page = (uint8_t)page;
            CHECK(tod_world_view_modal_hit(wv, portal_game, 800, 600,
                                          417, 21 + (gate % 5) * 83 + 10,
                                          &row) == TOD_WV_MOD_ROW);
            CHECK(row == gate);
        }
        wv->ui.teleport_bg.rgba = NULL;
        wv->ui.btn_cancel_r.rgba = NULL;
        wv->ui.loaded = false;
        wv->show_portals = false;
        wv->portal_page = 0;
    }

    window_ready = tod_window_init(&win, 640, 480, 0) == 0;
    if (window_ready && tod_presenter_init(&pres, &win, TOD_RDRV_SW) == 0) {
        CHECK(pres.w > 0 && pres.h > 0 &&
              (size_t)pres.w * (size_t)pres.h <= (size_t)4096 * 4096);
        if (pres.w != c.w || pres.h != c.h) {
            tod_canvas_free(&c);
            CHECK(tod_canvas_init(&c, pres.w, pres.h) == 0);
            tod_world_view_render(wv, &c, g);
        }
        size_t bytes = c.stride * (size_t)c.h;
        back = malloc(bytes);
        CHECK(back != NULL);
        CHECK(tod_presenter_draw_rgba(&pres, c.rgba, c.w, c.h, c.stride) == 0);
        CHECK(tod_presenter_readback(&pres, back, c.stride) == 0);
        CHECK(tod_fnv1a64(back, bytes) == tod_fnv1a64(c.rgba, bytes));
        CHECK(memcmp(back, c.rgba, bytes) == 0);
    } else {
        fputs("playable: software presenter unavailable\n", stderr);
    }

    result = 0;
cleanup:
    free(portal_game);
    free(back);
    tod_presenter_shutdown(&pres);
    if (window_ready)
        tod_window_shutdown(&win);
    tod_canvas_free(&c);
    if (wv) {
        wv->ui.teleport_bg.rgba = NULL;
        wv->ui.btn_cancel_r.rgba = NULL;
        wv->ui.loaded = false;
    }
    tod_world_view_shutdown(wv);
    free(wv);
    return result;
}

static int64_t distance_squared(const tod_game_hero *a, const tod_game_hero *b)
{
    int64_t dx = a->x / FP - b->x / FP;
    int64_t dy = a->y / FP - b->y / FP;
    return dx * dx + dy * dy;
}

static int test_gameplay(tod_game *g)
{
    int result = 1;
    tod_game_waypoint pts[TOD_GAME_MAX_PATH];
    size_t plen = 0;
    CHECK(tod_game_world_blocked(g, 620, 430));
    CHECK(tod_game_find_path(g, 420, 440, 740, 440, pts, TOD_GAME_MAX_PATH, &plen) == 0);
    CHECK(plen > 1 && plen <= TOD_GAME_MAX_PATH);
    CHECK(pts[plen - 1].x == 740 && pts[plen - 1].y == 440);
    bool detour = false;
    for (size_t i = 0; i < plen; ++i) {
        CHECK(!tod_game_world_blocked(g, pts[i].x, pts[i].y));
        detour |= pts[i].y < 380 || pts[i].y > 480;
    }
    CHECK(detour);

    /* Keep enemy AI out of the movement and formation checks. */
    CHECK(g->actor_count > 1 && strcmp(g->actors[1].id, "Yamainu") == 0);
    for (size_t i = 0; i < g->actor_count; ++i)
        if (g->actors[i].hostile)
            g->actors[i].active = false;

    tod_game_hero *leader = &g->party[0];
    int64_t start_x = leader->x;
    tod_game_cmd cmd = idle;
    cmd.move_dx = 1;
    tod_game_tick(g, &cmd);
    CHECK(leader->x > start_x);
    for (int i = 0; i < 80; ++i) {
        tod_game_tick(g, &cmd);
        CHECK(!tod_game_world_blocked(g, (int32_t)(leader->x / FP),
                                      (int32_t)(leader->y / FP)));
    }
    CHECK(leader->y == 440 * FP);
    CHECK(leader->x >= (580 - leader->speed_px) * FP && leader->x < 580 * FP);
    int64_t stopped_x = leader->x;
    tod_game_tick(g, &cmd);
    CHECK(leader->x == stopped_x);

    /* Put the Archer beyond both companions' formation radius. */
    tod_game_hero *archer = &g->party[2];
    CHECK(strcmp(archer->id, "Archer") == 0);
    archer->x = 420 * FP;
    archer->y = 280 * FP;
    int64_t before[2] = {distance_squared(leader, archer),
                         distance_squared(&g->party[1], archer)};
    cmd = idle;
    cmd.select_hero = 2;
    tod_game_tick(g, &cmd);
    for (int i = 0; i < 8; ++i)
        tod_game_tick(g, &idle);
    CHECK(g->active_hero == 2);
    CHECK(distance_squared(leader, archer) < before[0]);
    CHECK(distance_squared(&g->party[1], archer) < before[1]);

    /* Isolate a ranged encounter on open ground so loot lands out of reach. */
    tod_game_actor *enemy = &g->actors[1];
    enemy->active = true;
    enemy->x = enemy->spawn_x = 420 * FP;
    enemy->y = enemy->spawn_y = 100 * FP;
    enemy->speed_px = 0;
    int32_t enemy_hp = enemy->hp;
    cmd = idle;
    cmd.click_world = true;
    cmd.click_world_x = 420;
    cmd.click_world_y = 100;
    cmd.attack_pressed = true;
    tod_game_tick(g, &cmd);
    CHECK(g->selected_actor == 1);
    cmd.click_world = false;
    for (int i = 0; i < 40 && enemy->hp == enemy_hp; ++i)
        tod_game_tick(g, &cmd);
    CHECK(enemy->alive && enemy->hp < enemy_hp);
    for (int i = 0; i < 240 && enemy->alive; ++i)
        tod_game_tick(g, &cmd);
    CHECK(!enemy->alive && g->kills >= 1 && archer->xp > 0);

    CHECK(g->loot[0].active);
    cmd = idle;
    cmd.click_world = true;
    cmd.click_world_x = g->loot[0].x;
    cmd.click_world_y = g->loot[0].y;
    tod_game_tick(g, &cmd);
    cmd = idle;
    cmd.pickup_pressed = true;
    for (int i = 0; i < 80 && g->loot[0].active; ++i)
        tod_game_tick(g, &cmd);
    CHECK(!g->loot[0].active);
    CHECK(g->gold > 150 || g->health_potions > 3 || g->ki_potions > 2 ||
          g->inv[2].occupied);

    CHECK(strcmp(g->inv[0].name, "Steel Katana +6") == 0);
    int32_t weapon_min = leader->weapon_min, weapon_max = leader->weapon_max;
    cmd = idle;
    cmd.select_hero = 0;
    cmd.equip_inv_idx = 0;
    tod_game_tick(g, &cmd);
    CHECK(g->inv[0].equipped_by == 0);
    CHECK(leader->weapon_min == weapon_min + 6 && leader->weapon_max == weapon_max + 6);

    leader->hp = leader->max_hp - 25;
    int32_t potions = g->health_potions;
    CHECK(potions > 0);
    cmd = idle;
    cmd.use_hp_potion = true;
    tod_game_tick(g, &cmd);
    CHECK(leader->hp == leader->max_hp && g->health_potions == potions - 1);

    result = 0;
cleanup:
    return result;
}

static bool reserved_path_parts(const tod_platform_reserved_file *rf,
                                char *path_out, size_t path_size,
                                char *dir_out, size_t dir_size)
{
    const char *p = tod_platform_reserved_path(rf);
    if (p == NULL)
        return false;
    size_t len = strlen(p);
    if (len >= path_size || len >= dir_size)
        return false;
    if (path_out != NULL)
        strcpy(path_out, p);
    strcpy(dir_out, p);
    char *suffix = strrchr(dir_out, '/');
    if (suffix == NULL || strcmp(suffix, "/smoke.todsav") != 0)
        return false;
    *suffix = '\0';
    return true;
}

static int test_save(const tod_game *g)
{
    static const uint8_t unrelated[] = "unrelated";
    enum { HEADER_SIZE = 48, SHA_OFFSET = 16, CANVAS_W_OFFSET = HEADER_SIZE + 8 + 4 * 8 };
    static const uint8_t invalid_canvas_w[] = {0x9f, 0x86, 0x01, 0x00}; /* 99999, little-endian. */
    int result = 1;
    tod_game *g2 = calloc(1, sizeof *g2);
    tod_game *forged = NULL;
    uint8_t *buf = NULL, *raw = NULL, *bad = NULL, *ebuf = NULL;
    uint8_t *forged_buf = NULL;
    size_t len = 0, rlen = 0, elen = 0;
    size_t forged_len = 0;
    bool wrote_atomic = false;
    tod_platform_reserved_file *atomic_rf = NULL;
    char atomic_path[512], atomic_dir[512];
    tod_platform_reserved_file *temp_rf = NULL;
    uint8_t *temp_raw = NULL, *unrel_raw = NULL;
    size_t temp_len = 0, unrel_len = 0;
    char saved_path[512], saved_dir[512];
    bool created_unrelated = false;

    CHECK(g2 != NULL);
    tod_game_init_synthetic(g2, 999, 640, 480);
    CHECK(tod_platform_write_atomic("/tmp/forbidden_tod_save.dat", "x", 1) != 0);
    CHECK(tod_platform_write_atomic("/./tmp/forbidden_tod_save.dat", "x", 1) != 0);
    CHECK(tod_platform_write_atomic("//tmp/forbidden_tod_save.dat", "x", 1) != 0);
    CHECK(tod_game_save_encode(g, &buf, &len) == 0);
    char level[64]; int hero_level; uint64_t gold;
    CHECK(tod_game_save_peek_summary(buf, len, level, sizeof level, &hero_level, &gold) == 0);
    CHECK(strcmp(level, g->level_name) == 0 && gold == (uint64_t)g->gold &&
          hero_level == (g->active_hero < TOD_GAME_PARTY ? g->party[g->active_hero].level : 1));
    uint64_t d0 = tod_game_digest(g);
    CHECK(len >= CANVAS_W_OFFSET + sizeof invalid_canvas_w && memcmp(buf, "TODSAV01", 8) == 0);
    const char *dirs[] = {TOD_TEST_TMP_DIR};
    atomic_rf = tod_platform_reserve_temp(dirs, 1, "test_atomic");
    CHECK(atomic_rf != NULL && reserved_path_parts(atomic_rf, NULL, 512, atomic_dir, sizeof atomic_dir));
    int ap_len = snprintf(atomic_path, sizeof atomic_path, "%s/atomic.todsav", atomic_dir);
    CHECK(ap_len > 0 && (size_t)ap_len < sizeof atomic_path);
    CHECK(tod_platform_write_atomic(atomic_path, buf, len) == 0);
    wrote_atomic = true;
    CHECK(tod_platform_read_file(atomic_path, TOD_GAME_SAVE_MAX_BYTES, &raw, &rlen) == 0);
    CHECK(rlen == len && memcmp(raw, buf, len) == 0);
    CHECK(remove(atomic_path) == 0);
    wrote_atomic = false;
    int atomic_cleanup = tod_platform_reserved_cleanup(atomic_rf);
    atomic_rf = NULL;
    CHECK(atomic_cleanup == 0);

    const char *bad_dirs[] = {"/tmp", "/./tmp", "//tmp"};
    CHECK(tod_platform_reserve_temp(bad_dirs, 3, "test_smoke") == NULL);
    CHECK(tod_platform_reserve_temp(dirs, 1, "") == NULL);
    CHECK(tod_platform_reserve_temp(dirs, 1, ".") == NULL);
    CHECK(tod_platform_reserve_temp(dirs, 1, "..") == NULL);
    CHECK(tod_platform_reserve_temp(dirs, 1, "../bad") == NULL);
    CHECK(tod_platform_reserve_temp(dirs, 1, "a/b") == NULL);
    temp_rf = tod_platform_reserve_temp(dirs, 1, "test_smoke");
    CHECK(temp_rf != NULL && tod_platform_reserved_path(temp_rf) != NULL);
    CHECK(tod_platform_reserved_write(temp_rf, buf, len) == 0);
    CHECK(tod_platform_reserved_read(temp_rf, TOD_GAME_SAVE_MAX_BYTES, &temp_raw, &temp_len) == 0);
    CHECK(temp_len == len && memcmp(temp_raw, buf, len) == 0);
    int temp_cleanup = tod_platform_reserved_cleanup(temp_rf);
    temp_rf = NULL;
    CHECK(temp_cleanup == 0);

    temp_rf = tod_platform_reserve_temp(dirs, 1, "test_smoke");
    CHECK(temp_rf != NULL);
    CHECK(reserved_path_parts(temp_rf, saved_path, sizeof saved_path, saved_dir, sizeof saved_dir));
    CHECK(tod_platform_reserved_write(temp_rf, buf, len) == 0);

    CHECK(remove(saved_path) == 0);
    FILE *uf = fopen(saved_path, "wb");
    CHECK(uf != NULL);
    created_unrelated = true;
    size_t unrelated_written = fwrite(unrelated, 1, sizeof unrelated - 1, uf);
    int unrelated_close = fclose(uf);
    CHECK(unrelated_written == sizeof unrelated - 1 && unrelated_close == 0);
    CHECK(tod_platform_reserved_write(temp_rf, buf, len) != 0);
    CHECK(tod_platform_reserved_read(temp_rf, TOD_GAME_SAVE_MAX_BYTES, &unrel_raw, &unrel_len) != 0);
    temp_cleanup = tod_platform_reserved_cleanup(temp_rf);
    temp_rf = NULL;
    CHECK(temp_cleanup != 0);
    CHECK(tod_platform_read_file(saved_path, 64, &unrel_raw, &unrel_len) == 0);
    CHECK(unrel_len == sizeof unrelated - 1 && memcmp(unrel_raw, unrelated, unrel_len) == 0);

    bad = malloc(len);
    CHECK(bad != NULL);
    memcpy(bad, buf, len);
    bad[len - 1] ^= 1u;
    uint64_t d_bad = tod_game_digest(g2);
    CHECK(d_bad != d0);
    CHECK(tod_game_save_decode(g2, bad, len) != 0);
    CHECK(tod_game_digest(g2) == d_bad);
    memcpy(bad, buf, len);
    bad[8] ^= 1u; /* Version byte, outside the payload checksum. */
    CHECK(tod_game_save_decode(g2, bad, len) != 0);
    CHECK(tod_game_digest(g2) == d_bad);

    forged = calloc(1, sizeof *forged);
    CHECK(forged != NULL);
    tod_game_init_synthetic(forged, 7, 640, 480);
    int64_t valid_x = forged->party[0].x;
    forged->party[0].x = (int64_t)2000000 * 65536;
    CHECK(tod_game_save_encode(forged, &forged_buf, &forged_len) != 0);
    forged->party[0].x = valid_x;
    CHECK(tod_game_save_encode(forged, &forged_buf, &forged_len) == 0);
    CHECK(forged_buf != NULL && forged_len >= CANVAS_W_OFFSET + sizeof invalid_canvas_w);

    /* The payload starts with the 8-byte tick and four 8-byte RNG words. */
    memcpy(forged_buf + CANVAS_W_OFFSET, invalid_canvas_w, sizeof invalid_canvas_w);
    tod_sha256_bytes(forged_buf + HEADER_SIZE, forged_len - HEADER_SIZE, forged_buf + SHA_OFFSET);
    CHECK(tod_game_save_decode(g2, forged_buf, forged_len) != 0);
    CHECK(tod_game_digest(g2) == d_bad);

    CHECK(tod_game_save_decode(g2, raw, rlen) == 0);
    CHECK(tod_game_digest(g2) == d0);

    forged->emlt_opened[0] = UINT64_C(0x55);
    forged->emlt_opened[3] = UINT64_C(0x8000000000000001);
    CHECK(tod_game_save_encode(forged, &ebuf, &elen) == 0);
    for (size_t k = 0; k < 8; ++k) g2->emlt_opened[k] = ~UINT64_C(0);
    CHECK(tod_game_save_decode(g2, ebuf, elen) == 0);
    CHECK(g2->emlt_opened[0] == UINT64_C(0x55));
    CHECK(g2->emlt_opened[3] == UINT64_C(0x8000000000000001));
    CHECK(g2->emlt_opened[7] == 0u);
    CHECK(tod_game_digest(g2) == tod_game_digest(forged));
    CHECK(tod_game_save_decode(g2, raw, rlen) == 0);
    CHECK(g2->emlt_opened[0] == 0u && g2->emlt_opened[3] == 0u);
    memset(forged->emlt_opened, 0, sizeof forged->emlt_opened);

    free(ebuf);
    ebuf = NULL;
    elen = 0;
    tod_game_set_canvas_size(g2, 320, 240);
    CHECK(g2->canvas_w == 320 && g2->canvas_h == 240);
    CHECK(tod_game_save_encode(g2, &ebuf, &elen) == 0);
    CHECK(tod_game_save_decode(g2, ebuf, elen) == 0);
    CHECK(g2->canvas_w == 320 && g2->canvas_h == 240);

    result = 0;
cleanup:
    if (wrote_atomic && remove(atomic_path) != 0) {
        perror(atomic_path);
        result = 1;
    }
    if (atomic_rf)
        tod_platform_reserved_cleanup(atomic_rf);
    if (temp_rf)
        tod_platform_reserved_cleanup(temp_rf);
    if (created_unrelated) {
        if (remove(saved_path) != 0) {
            perror(saved_path);
            result = 1;
        }
        if (remove(saved_dir) != 0) {
            perror(saved_dir);
            result = 1;
        }
    }
    free(temp_raw);
    free(unrel_raw);
    free(bad);
    free(raw);
    free(buf);
    free(ebuf);
    free(forged_buf);
    tod_game_shutdown(forged);
    free(forged);
    tod_game_shutdown(g2);
    free(g2);
    return result;
}

static int test_containers(void)
{
    int result = 1;
    tod_game *g = calloc(1, sizeof *g);
    CHECK(g);
    tod_game_init_synthetic(g, 7, 640, 480);
    g->lex.resources = calloc(2, sizeof *g->lex.resources);
    g->lex.sprites = calloc(2, sizeof *g->lex.sprites);
    CHECK(g->lex.resources && g->lex.sprites);
    g->lex.res_count = g->lex.sprite_count = 2;
    snprintf(g->lex.resources[0].name, sizeof g->lex.resources[0].name, "CHEST");
    snprintf(g->lex.resources[1].name, sizeof g->lex.resources[1].name, "Barrel");
    g->level_loaded = true;
    g->actor_count = 0;
    g->walk.width = g->walk.height = 100;
    g->walk.grid_bytes = 1250;
    g->walk.grid = calloc(g->walk.grid_bytes, 1);
    CHECK(g->walk.grid);
    g->stripped.uv_bbox[0] = -100; g->stripped.uv_bbox[3] = 100;
    g->has_walk = true;
    tod_game_hero *h = &g->party[g->active_hero];
    h->x = 100 * FP; h->y = 100 * FP;
    g->lex.sprites[0] = (tod_world_lex_sprite){.x=150, .y=100, .res_idx=0, .emlt_id=0};
    int32_t gx, gy;
    tod_world_walk_world_to_cell(&g->walk, &g->stripped, 116, 100, &gx, &gy);
    size_t wall_bit = (size_t)gy * g->walk.width + (size_t)gx;
    g->walk.grid[wall_bit >> 3] |= (uint8_t)(1u << (wall_bit & 7));
    tod_game_cmd blocked_cmd = idle;
    blocked_cmd.interact_pressed = true;
    tod_game_tick(g, &blocked_cmd);
    CHECK((g->emlt_opened[0] & 1) == 0);
    g->walk.grid[wall_bit >> 3] &= (uint8_t)~(1u << (wall_bit & 7));
    tod_world_walk_world_to_cell(&g->walk, &g->stripped, 150, 100, &gx, &gy);
    size_t container_bit = (size_t)gy * g->walk.width + (size_t)gx;
    g->walk.grid[container_bit >> 3] |= (uint8_t)(1u << (container_bit & 7));
    for (int i = 0; i < 2; ++i) {
        g->lex.sprites[i] = (tod_world_lex_sprite){.x=150, .y=100, .res_idx=(uint32_t)i, .emlt_id=i};
        tod_game_cmd cmd = idle;
        cmd.interact_pressed = true;
        tod_game_tick(g, &cmd);
        CHECK((g->emlt_opened[0] & (UINT64_C(1) << i)) != 0);
        size_t count = 0;
        for (size_t j = 0; j < TOD_GAME_MAX_LOOT; ++j) count += g->loot[j].active;
        CHECK(count >= (size_t)i + 1 && count <= (size_t)(i + 1) * 2);
    }
    result = 0;
cleanup:
    if (g) { tod_game_shutdown(g); free(g); }
    return result;
}

static int test_auto_loot(void)
{
    int result = 1;
    tod_game *g = calloc(1, sizeof *g);
    CHECK(g);
    tod_game_init_synthetic(g, 42, 640, 480);
    g->actor_count = 0;
    int32_t x = (int32_t)(g->party[0].x / FP), y = (int32_t)(g->party[0].y / FP);
    g->loot[0] = (tod_game_loot){.active = true, .kind = TOD_LOOT_GOLD,
        .x = x + 36, .y = y, .amount = 1};
    g->loot[1] = (tod_game_loot){.active = true, .kind = TOD_LOOT_SWORD,
        .x = x + 36, .y = y, .amount = 1};
    int32_t initial_gold = g->gold;
    tod_game_cmd cmd = idle;
    cmd.auto_loot_mode = TOD_AUTOLOOT_OFF;
    tod_game_tick(g, &cmd);
    CHECK(g->loot[0].active && g->loot[1].active && g->gold == initial_gold);
    cmd.pickup_pressed = true;
    tod_game_tick(g, &cmd);
    CHECK(!g->loot[0].active && !g->loot[1].active && g->gold == initial_gold + 1);

    const tod_loot_kind kinds[] = {TOD_LOOT_GOLD, TOD_LOOT_HP_POTION, TOD_LOOT_KI_POTION,
        TOD_LOOT_ANTIDOTE, TOD_LOOT_RESTORATIVE, TOD_LOOT_SWORD, TOD_LOOT_ARMOR, TOD_LOOT_GOLD};
    for (size_t i = 0; i < sizeof kinds / sizeof kinds[0]; ++i)
        g->loot[i] = (tod_game_loot){.active = true, .kind = kinds[i],
            .x = x + (i == 7 ? 43 : i == 5 ? 36 : 42), .y = y, .amount = 1};
    int32_t gold = g->gold, hp = g->health_potions, ki = g->ki_potions;
    int32_t antidote = g->antidote_potions, restorative = g->restorative_potions;
    tod_game_item inv[TOD_GAME_INV_MAX];
    memcpy(inv, g->inv, sizeof inv);
    cmd = idle;
    cmd.auto_loot_mode = TOD_AUTOLOOT_CONSUMABLES;
    tod_game_tick(g, &cmd);
    for (size_t i = 0; i < 5; ++i) CHECK(!g->loot[i].active);
    for (size_t i = 5; i < 8; ++i) CHECK(g->loot[i].active);
    CHECK(g->gold == gold + 1 && g->health_potions == hp + 1 && g->ki_potions == ki + 1);
    CHECK(g->antidote_potions == antidote + 1 && g->restorative_potions == restorative + 1);
    CHECK(memcmp(inv, g->inv, sizeof inv) == 0);
    result = 0;
cleanup:
    if (g) { tod_game_shutdown(g); free(g); }
    return result;
}

int main(void)
{
    int result = 1;
    if (getenv("SDL_VIDEODRIVER") == NULL)
        setenv("SDL_VIDEODRIVER", "dummy", 1);

    tod_game *g = calloc(1, sizeof *g);
    CHECK(g != NULL);
    tod_game_init_synthetic(g, 42, 640, 480);
    CHECK(test_render(g) == 0);
    CHECK(test_gameplay(g) == 0);
    CHECK(test_save(g) == 0);
    CHECK(test_containers() == 0);
    CHECK(test_auto_loot() == 0);
    result = 0;
cleanup:
    tod_window_set_cursor_visible(true);
    tod_game_shutdown(g);
    free(g);
    return result;
}
