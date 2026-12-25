/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "sim/orig_save.h"
#include "platform/platform.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char *const classes[] = {
    "Leader", "Swordsman", "Archer", "Wizard", "Berserker", "Brick", "Ninja"
};
typedef struct { int32_t v[7]; unsigned mask; } hero_record;
typedef struct {
    char clan[32], level[64];
    int32_t gold;
    hero_record heroes[7];
    unsigned clan_mask;
} imported;

static bool number(const char *s, int32_t max, int32_t *out)
{
    int32_t n = 0;
    if (!*s) return false;
    for (; *s; ++s) {
        if (*s < '0' || *s > '9' || n > (max - (*s - '0')) / 10) return false;
        n = n * 10 + (*s - '0');
    }
    if (n > max) return false;
    *out = n;
    return true;
}
static bool valid_hero(const hero_record *h)
{
    return h->mask == 127 && h->v[0] >= 1 && h->v[0] <= 99 &&
        h->v[1] >= 1 && h->v[1] <= 9999 && h->v[2] <= 9999 &&
        h->v[3] >= 1 && h->v[3] <= 500 && h->v[4] >= 1 && h->v[4] <= 500 &&
        h->v[5] >= 1 && h->v[5] <= 500 && h->v[6] <= 500;
}
static bool copy_field(char *dst, size_t cap, const char *s)
{
    size_t n = strlen(s);
    if (!n || n >= cap) return false;
    memcpy(dst, s, n + 1);
    return true;
}
static char *trim(char *s)
{
    char *end;
    while (*s == ' ' || *s == '\t') ++s;
    end = s + strlen(s);
    while (end > s && (end[-1] == ' ' || end[-1] == '\t' || end[-1] == '\r')) *--end = 0;
    return s;
}
static bool parse_text(const uint8_t *buf, size_t len, imported *out)
{
    static const char *const keys[] = {"Level", "HP", "Ki", "STR", "DEX", "VIT", "CHA"};
    char *text = malloc(len + 1), *line;
    int section = -1;
    bool ok = false;
    if (!text) return false;
    memcpy(text, buf, len); text[len] = 0;
    if (memchr(text, 0, len)) goto done;
    line = text;
    while (*line) {
        char *next = strchr(line, '\n'), *s, *eq;
        if (next) *next++ = 0;
        s = trim(line);
        if (!*s || *s == ';' || *s == '#') goto next_line;
        if (*s == '[') {
            size_t n = strlen(s);
            if (n < 3 || s[n - 1] != ']') goto done;
            s[n - 1] = 0;
            if (!strcmp(s + 1, "Clan")) section = 7;
            else if (!strncmp(s + 1, "Hero.", 5)) {
                section = -1;
                for (int i = 0; i < 7; ++i) if (!strcmp(s + 6, classes[i])) section = i;
                if (section < 0 || out->heroes[section].mask) goto done;
            } else goto done;
            goto next_line;
        }
        eq = strchr(s, '=');
        if (!eq || section < 0) goto done;
        *eq++ = 0; s = trim(s); eq = trim(eq);
        if (section == 7) {
            unsigned bit;
            if (!strcmp(s, "ClanName")) { bit = 1; if (!copy_field(out->clan, sizeof out->clan, eq)) goto done; }
            else if (!strcmp(s, "Level")) { bit = 2; if (!copy_field(out->level, sizeof out->level, eq)) goto done; }
            else if (!strcmp(s, "Gold")) { bit = 4; if (!number(eq, 10000000, &out->gold)) goto done; }
            else goto done;
            if (out->clan_mask & bit) goto done;
            out->clan_mask |= bit;
        } else {
            int k;
            for (k = 0; k < 7 && strcmp(s, keys[k]); ++k) {}
            if (k == 7 || (out->heroes[section].mask & (1u << k)) ||
                !number(eq, 10000000, &out->heroes[section].v[k])) goto done;
            out->heroes[section].mask |= 1u << k;
        }
next_line:
        if (!next) break;
        line = next;
    }
    if (out->clan_mask != 7) goto done;
    { unsigned count = 0;
      for (int i = 0; i < 7; ++i) if (out->heroes[i].mask) {
          if (!valid_hero(&out->heroes[i])) goto done;
          ++count;
      }
      ok = count != 0;
    }
done:
    free(text);
    return ok;
}
/* The original layout is unverified. Only this narrow heuristic record shape is
 * accepted: NUL-terminated ASCII/UTF-16LE class name followed immediately by
 * seven little-endian 32-bit values in Level, HP, Ki, STR, DEX, VIT, CHA order. */
static size_t match_string(const uint8_t *b, size_t len, size_t pos, const char *s, bool wide)
{
    size_t n = strlen(s), step = wide ? 2u : 1u;
    if (n + 1 > (len - pos) / step) return 0;
    for (size_t i = 0; i <= n; ++i)
        if (b[pos + i * step] != (uint8_t)s[i] || (wide && b[pos + i * step + 1] != 0)) return 0;
    return (n + 1) * step;
}
static uint32_t le32(const uint8_t *p)
{
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}
static bool parse_binary(const uint8_t *b, size_t len, imported *out)
{
    static const char *const levels[] = {"Citadel1_Shrine", "Wilder", "Cave"};
    unsigned count = 0;
    for (size_t p = 0; p < len; ++p) {
        for (size_t i = 0; i < sizeof levels / sizeof levels[0]; ++i)
            for (int wide = 0; wide < 2; ++wide)
                if (match_string(b, len, p, levels[i], wide != 0)) {
                    if (out->level[0] && strcmp(out->level, levels[i])) return false;
                    copy_field(out->level, sizeof out->level, levels[i]);
                }
        for (int i = 0; i < 7; ++i) for (int wide = 0; wide < 2; ++wide) {
            size_t n = match_string(b, len, p, classes[i], wide != 0);
            if (!n) continue;
            if (len - p - n < 28 || out->heroes[i].mask) return false;
            for (int k = 0; k < 7; ++k) {
                uint32_t v = le32(b + p + n + (size_t)k * 4);
                if (v > 10000000) return false;
                out->heroes[i].v[k] = (int32_t)v;
            }
            out->heroes[i].mask = 127;
            if (!valid_hero(&out->heroes[i])) return false;
            ++count;
        }
    }
    return out->level[0] && count;
}
static tod_game_hero *find_hero(tod_game *g, const char *id, size_t *index)
{
    for (size_t i = 0; i < TOD_GAME_ROSTER_MAX; ++i) {
        tod_game_hero *h = i < TOD_GAME_PARTY ? &g->party[i] : &g->reserves[i - TOD_GAME_PARTY];
        if (!strcmp(h->id, id)) { *index = i; return h; }
    }
    return NULL;
}
bool tod_orig_save_import_buf(const uint8_t *buf, size_t len, tod_game *dst, tod_orig_save_report *report)
{
    imported data = {0};
    tod_orig_save_report result = {0};
    tod_game_hero *heroes[7] = {0};
    size_t indices[7] = {0};
    bool binary;
    if (!buf || !dst || len < 32 || len > TOD_ORIG_SAVE_MAX_BYTES) goto fail;
    if (!memcmp(buf, "TODS", 4)) {
        if (report) { memset(report, 0, sizeof *report); snprintf(report->summary, sizeof report->summary, "Native TODS save; use the native save loader."); }
        return false;
    }
    binary = memchr(buf, 0, len) != NULL;
    if (binary ? !parse_binary(buf, len, &data) : !parse_text(buf, len, &data)) goto fail;
    for (int i = 0; i < 7; ++i) if (data.heroes[i].mask) {
        heroes[i] = find_hero(dst, classes[i], &indices[i]);
        if (!heroes[i]) goto fail;
    }
    for (int i = 0; i < 7; ++i) if (heroes[i]) {
        tod_game_hero *h = heroes[i]; const int32_t *v = data.heroes[i].v;
        h->level = v[0]; h->hp = v[1]; if (h->max_hp < h->hp) h->max_hp = h->hp;
        h->ki = v[2]; if (h->max_ki < h->ki) h->max_ki = h->ki;
        if (h->ki_max_cap < h->max_ki) h->ki_max_cap = h->max_ki;
        h->str = v[3]; h->dex = v[4]; h->vit = v[5]; h->charisma = v[6];
        if (h->str_max < h->str) h->str_max = h->str;
        if (h->dex_max < h->dex) h->dex_max = h->dex;
        if (h->vit_max < h->vit) h->vit_max = h->vit;
        if (h->cha_max < h->charisma) h->cha_max = h->charisma;
        h->alive = true;
        tod_game_recompute_hero_gear(dst, indices[i]);
        ++result.heroes_imported;
    }
    if (!binary) dst->gold = data.gold;
    memcpy(result.clan_name, data.clan, sizeof result.clan_name);
    memcpy(result.level_name, data.level, sizeof result.level_name);
    result.gold = dst->gold; result.unsupported_sections = 1;
    snprintf(result.summary, sizeof result.summary, binary ?
             "Heuristic binary import: %u heroes; gold, quest and world sections unmapped." :
             "Imported %u heroes; original quest and world sections unmapped.", result.heroes_imported);
    if (report) *report = result;
    return true;
fail:
    if (report) { memset(report, 0, sizeof *report); snprintf(report->summary, sizeof report->summary, "Invalid or unrecognized original save."); }
    return false;
}
bool tod_orig_save_import_file(const char *path, tod_game *dst, tod_orig_save_report *report)
{
    uint8_t *buf = NULL; size_t len = 0; bool ok;
    if (!path || tod_platform_read_file(path, TOD_ORIG_SAVE_MAX_BYTES, &buf, &len) != 0) {
        if (report) { memset(report, 0, sizeof *report); snprintf(report->summary, sizeof report->summary, "Unable to read original save."); }
        return false;
    }
    ok = tod_orig_save_import_buf(buf, len, dst, report);
    free(buf);
    return ok;
}
