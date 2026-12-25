/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "sim/orig_save.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #x); result = 1; goto cleanup; } } while (0)

static size_t record(uint8_t *b, size_t p, const char *name, const uint32_t values[7])
{
    size_t n = strlen(name) + 1;
    memcpy(b + p, name, n); p += n;
    for (size_t i = 0; i < 7; ++i) {
        uint32_t v = values[i];
        for (int j = 0; j < 4; ++j) { b[p++] = (uint8_t)v; v >>= 8; }
    }
    return p;
}
int main(void)
{
    static const char text[] = "[Clan]\nClanName=Moon\nLevel=Citadel1_Shrine\nGold=1234\n"
        "[Hero.Leader]\nLevel=12\nHP=321\nKi=50\nSTR=100\nDEX=80\nVIT=90\nCHA=60\n"
        "[Hero.Ninja]\nLevel=7\nHP=222\nKi=40\nSTR=30\nDEX=40\nVIT=50\nCHA=25\n";
    static const uint32_t leader[] = {10, 300, 50, 90, 80, 70, 60};
    static const uint32_t wizard[] = {8, 200, 80, 30, 40, 50, 60};
    int result = 0;
    tod_game *g = calloc(1, sizeof *g), *loaded = calloc(1, sizeof *loaded), *before = malloc(sizeof *before);
    uint8_t binary[256] = {0}, garbage[64], *native = NULL;
    size_t len = 0, pos = 0;
    tod_orig_save_report report;
    CHECK(g && loaded && before);
    tod_game_init_synthetic(g, 1, 640, 480);
    tod_game_init_synthetic(loaded, 2, 640, 480);
    CHECK(tod_orig_save_import_buf((const uint8_t *)text, strlen(text), g, &report));
    CHECK(g->gold == 1234 && g->party[0].level == 12 && g->party[0].hp == 321);
    CHECK(g->party[0].str == 100 && g->reserves[2].level == 7 && g->reserves[2].dex == 40);
    CHECK(!strcmp(report.clan_name, "Moon") && !strcmp(report.level_name, "Citadel1_Shrine"));
    CHECK(report.gold == 1234 && report.heroes_imported == 2 && report.unsupported_sections);
    CHECK(tod_game_save_encode(g, &native, &len) == 0);
    CHECK(tod_game_save_decode(loaded, native, len) == 0);
    CHECK(loaded->gold == 1234 && loaded->party[0].level == 12 && loaded->reserves[2].dex == 40);
    memcpy(before, g, sizeof *g);
    CHECK(!tod_orig_save_import_buf(native, len, g, &report));
    CHECK(strstr(report.summary, "TODS") && !memcmp(before, g, sizeof *g));
    CHECK(!tod_orig_save_import_buf(NULL, 0, g, &report) && !memcmp(before, g, sizeof *g));
    memset(garbage, 0xa5, sizeof garbage);
    CHECK(!tod_orig_save_import_buf(garbage, sizeof garbage, g, &report) && !memcmp(before, g, sizeof *g));
    CHECK(!tod_orig_save_import_buf(garbage, TOD_ORIG_SAVE_MAX_BYTES + 1u, g, &report) && !memcmp(before, g, sizeof *g));
    memcpy(binary, "Citadel1_Shrine", sizeof "Citadel1_Shrine"); pos = sizeof "Citadel1_Shrine";
    pos = record(binary, pos, "Leader", leader);
    pos = record(binary, pos, "Wizard", wizard);
    CHECK(tod_orig_save_import_buf(binary, pos, g, &report));
    CHECK(g->party[0].level == 10 && g->party[3].level == 8 && g->party[3].ki == 80);
    CHECK(report.heroes_imported == 2 && report.unsupported_sections && !strcmp(report.level_name, "Citadel1_Shrine"));
    memcpy(before, g, sizeof *g);
    binary[sizeof "Citadel1_Shrine" + sizeof "Leader"] = 0;
    CHECK(!tod_orig_save_import_buf(binary, pos, g, &report) && !memcmp(before, g, sizeof *g));
cleanup:
    free(native); free(before);
    if (g) tod_game_shutdown(g);
    if (loaded) tod_game_shutdown(loaded);
    free(g); free(loaded);
    return result;
}
