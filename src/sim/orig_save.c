/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "sim/orig_save.h"
#include "platform/platform.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char *const classes[] = {"Leader", "Swordsman", "Archer", "Wizard", "Berserker", "Brick", "Ninja"};
typedef struct { int32_t v[7]; unsigned mask; } hero_record;
typedef struct {
    char clan[32], level[64];
    int32_t gold;
    hero_record heroes[7];
    size_t hero_offset[7];
    unsigned hero_sections;
    unsigned clan_mask, quest_mask, campaign_mask, world_mask, door_mask;
    bool explicit_level;
    uint8_t quest_fields[12];
    size_t quest_offset[12];
    uint32_t status[12], progress[12], obj[12], campaign[3], world[6];
    uint64_t doors[8];
    size_t level_offset, quest12_offset, victory_offset, ng_offset, cycle_offset;
} imported;

static bool error(tod_orig_save_report *r, tod_orig_save_status status, size_t offset, const char *message)
{
    r->status = status; r->error_offset = offset;
    snprintf(r->summary, sizeof r->summary, "%s", message);
    return false;
}
static bool parse_uint(const char *s, uint64_t max, bool hex, uint64_t *out)
{
    uint64_t n = 0; unsigned base = 10;
    if (hex && s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) { base = 16; s += 2; }
    if (!*s) return false;
    for (; *s; ++s) {
        unsigned d;
        if (*s >= '0' && *s <= '9') d = (unsigned)(*s - '0');
        else if (base == 16 && *s >= 'a' && *s <= 'f') d = (unsigned)(*s - 'a') + 10;
        else if (base == 16 && *s >= 'A' && *s <= 'F') d = (unsigned)(*s - 'A') + 10;
        else return false;
        if (d >= base || d > max || n > (max - d) / base) return false;
        n = n * base + d;
    }
    *out = n; return true;
}
static bool copy_field(char *dst, size_t cap, const char *s)
{
    size_t n = strlen(s); if (!n || n >= cap) return false;
    memcpy(dst, s, n + 1); return true;
}
static char *trim(char *s)
{
    char *end; while (*s == ' ' || *s == '\t') ++s;
    end = s + strlen(s); while (end > s && (end[-1] == ' ' || end[-1] == '\t' || end[-1] == '\r')) *--end = 0;
    return s;
}
static bool valid_hero(const hero_record *h)
{
    return h->mask == 127 && h->v[0] >= 1 && h->v[0] <= 99 && h->v[1] >= 0 && h->v[1] <= 9999 &&
        h->v[2] >= 0 && h->v[2] <= 9999 && h->v[3] >= 1 && h->v[3] <= 500 &&
        h->v[4] >= 1 && h->v[4] <= 500 && h->v[5] >= 1 && h->v[5] <= 500 && h->v[6] >= 0 && h->v[6] <= 500;
}
static bool campaign_valid(const imported *d, tod_orig_save_report *r)
{
    const bool no_victory = (d->campaign_mask & 1u) && !d->campaign[0];
    const bool locked = (d->campaign_mask & 2u) && !d->campaign[1];
    if ((d->quest_mask & (1u << 11)) && d->status[11] == TOD_QSTAT_DONE && (no_victory || locked))
        return error(r, TOD_ORIG_SAVE_ERR_CONFLICT, no_victory ? d->victory_offset : d->ng_offset,
                     "Completed SQ12 requires campaign victory and NG+ unlock.");
    if (no_victory && (d->campaign_mask & 2u) && d->campaign[1])
        return error(r, TOD_ORIG_SAVE_ERR_CONFLICT, d->ng_offset, "NG+ unlock requires campaign victory.");
    if ((no_victory || locked) && (d->campaign_mask & 4u) && d->campaign[2])
        return error(r, TOD_ORIG_SAVE_ERR_CONFLICT, d->cycle_offset,
                     "A positive NG+ cycle requires campaign victory and NG+ unlock.");
    return true;
}

static bool finish(imported *d, tod_orig_save_report *r, size_t eof, bool text)
{
    unsigned heroes = 0;
    if (!(d->clan_mask & 2) || (text && (d->clan_mask & 7) != 7))
        return error(r, TOD_ORIG_SAVE_ERR_MISSING_REQUIRED, eof, "Missing clan or level data.");
    for (int i = 0; i < 7; ++i) {
        if (!(d->hero_sections & (1u << i)) && !d->heroes[i].mask) continue;
        if (d->heroes[i].mask != 127)
            return error(r, TOD_ORIG_SAVE_ERR_MISSING_REQUIRED, d->hero_offset[i], "Incomplete hero.");
        if (!valid_hero(&d->heroes[i]))
            return error(r, TOD_ORIG_SAVE_ERR_RANGE, d->hero_offset[i], "Invalid hero record.");
        ++heroes;
    }
    if (!heroes) return error(r, TOD_ORIG_SAVE_ERR_MISSING_REQUIRED, eof, "Missing hero.");
    if (!campaign_valid(d, r)) return false;
    if ((d->quest_mask & (1u << 11)) && d->status[11] == TOD_QSTAT_DONE) {
        /* Preserve the presence mask for partial-import reporting. */
        d->campaign[0] = d->campaign[1] = 1;
    }
    return true;
}

static bool parse_text(const uint8_t *buf, size_t len, imported *d, tod_orig_save_report *r)
{
    size_t lineno = 1;
    static const char *const keys[] = {"Level", "HP", "Ki", "STR", "DEX", "VIT", "CHA"};
    static const uint32_t mins[] = {1,0,0,1,1,1,0}, maxs[] = {99,9999,9999,500,500,500,500};
    static const char *const wk[] = {"Kills", "Transitions", "HealthPotions", "KiPotions", "AntidotePotions", "RestorativePotions"};
    char *text = malloc(len + 1), *line; int section = -1; bool ok = false;
    if (!text) return error(r, TOD_ORIG_SAVE_ERR_IO, 0, "Out of memory.");
    memcpy(text, buf, len); text[len] = 0; line = text;
    char *end = text + len;
    while (line < end) {
        char *next = strchr(line, '\n'), *s, *eq; uint64_t v;
        if (next) *next++ = 0;
        s = trim(line);
        if (!*s || *s == ';' || *s == '#') goto next_line;
        if (*s == '[') {
            size_t n = strlen(s); if (n < 3 || s[n-1] != ']') goto syntax;
            s[n-1] = 0; section = -1;
            if (!strcmp(s+1, "Clan")) section = 7;
            else if (!strcmp(s+1, "Quests")) section = 8;
            else if (!strcmp(s+1, "World")) section = 9;
            else if (!strncmp(s+1, "Hero.", 5)) for (int i=0;i<7;++i) if (!strcmp(s+6, classes[i])) section=i;
            if (section < 0) goto syntax;
            if (section < 7) {
                if (d->hero_sections & (1u << section)) goto duplicate;
                d->hero_sections |= 1u << section;
                d->hero_offset[section] = lineno;
            }
            goto next_line;
        }
        eq = strchr(s, '='); if (!eq || section < 0) goto syntax;
        *eq++ = 0; s = trim(s); eq = trim(eq);
        if (section == 7) {
            unsigned bit;
            if (!strcmp(s,"ClanName")) { bit=1; if (d->clan_mask & bit) goto duplicate; if (!copy_field(d->clan,sizeof d->clan,eq)) goto range; }
            else if (!strcmp(s,"Level")) { bit=2; if (d->clan_mask & bit) goto duplicate; if (!copy_field(d->level,sizeof d->level,eq)) goto range; d->level_offset=lineno; }
            else if (!strcmp(s,"Gold")) { bit=4; if (d->clan_mask & bit) goto duplicate; if (!parse_uint(eq,10000000,false,&v)) goto range; d->gold=(int32_t)v; }
            else goto syntax;
            d->clan_mask |= bit;
        } else if (section < 7) {
            int k; for (k=0;k<7 && strcmp(s,keys[k]);++k) {} if (k==7) goto syntax;
            if (d->heroes[section].mask & (1u << k)) goto duplicate;
            if (!parse_uint(eq,maxs[k],false,&v) || v < mins[k]) goto range;
            d->heroes[section].v[k]=(int32_t)v; d->heroes[section].mask |= 1u << k;
        } else if (section == 8) {
            int idx = -1;
            if (strlen(s)==4 && s[0]=='S' && s[1]=='Q' && s[2]>='0' && s[2]<='9' && s[3]>='0' && s[3]<='9') idx=(s[2]-'0')*10+s[3]-'0'-1;
            if (idx >= 0 && idx < 12) {
                char *part=eq; uint32_t vals[3]={0};
                if (d->quest_mask & (1u << idx)) goto duplicate;
                for (int k=0;k<3;++k) {
                    char *comma=strchr(part,','); if (comma) *comma++=0;
                    if (!parse_uint(trim(part), k==0 ? 2 : k==1 ? 10000 : 65535, false, &v)) goto range;
                    vals[k] = (uint32_t)v;
                    ++d->quest_fields[idx];
                    if (!comma) break;
                    if (k == 2) goto syntax;
                    part = comma;
                }
                d->status[idx]=vals[0]; d->progress[idx]=vals[1]; d->obj[idx]=vals[2]; d->quest_mask |= 1u << idx;
                d->quest_offset[idx] = lineno;
                if (idx==11) d->quest12_offset=lineno;
            } else {
                int k = !strcmp(s,"CampaignVictory") ? 0 : !strcmp(s,"NGPlusUnlocked") ? 1 : !strcmp(s,"NGPlusCycle") ? 2 : -1;
                if (k<0) goto syntax;
                if (d->campaign_mask & (1u << k)) goto duplicate;
                if (!parse_uint(eq,k==2 ? 999 : 1,false,&v)) goto range;
                d->campaign[k]=(uint32_t)v; d->campaign_mask |= 1u << k;
                if (k == 0) d->victory_offset = lineno;
                if (k == 1) d->ng_offset = lineno;
                if (k == 2) d->cycle_offset = lineno;
            }
        } else {
            int k; for (k=0;k<6 && strcmp(s,wk[k]);++k) {}
            if (k<6) {
                if (d->world_mask & (1u << k)) goto duplicate;
                if (!parse_uint(eq,k<2 ? 10000000 : 100000000,false,&v)) goto range;
                d->world[k]=(uint32_t)v; d->world_mask |= 1u << k;
            } else if (!strncmp(s,"OpenedMask",10) && s[10]>='0' && s[10]<='7' && !s[11]) {
                k=s[10]-'0'; if (d->door_mask & (1u << k)) goto duplicate;
                if (!parse_uint(eq,UINT64_MAX,true,&v)) goto range;
                d->doors[k]=v; d->door_mask |= 1u << k;
            } else goto syntax;
        }
next_line:
        line = next ? next : end;
        ++lineno;
    }
    ok = finish(d, r, lineno, true); goto done;
syntax: error(r,TOD_ORIG_SAVE_ERR_SYNTAX,lineno,"Invalid text syntax."); goto done;
duplicate: error(r,TOD_ORIG_SAVE_ERR_DUPLICATE,lineno,"Duplicate field or section."); goto done;
range: error(r,TOD_ORIG_SAVE_ERR_RANGE,lineno,"Invalid or out-of-range value.");
done: free(text); return ok;
}

static bool match_string(const uint8_t *b, size_t len, size_t p, const char *s, bool wide)
{
    size_t n = strlen(s);
    if (p > len || n >= (len - p) / (wide ? 2u : 1u)) return false;
    for (size_t i = 0; i < n; ++i)
        if (b[p + i * (wide ? 2u : 1u)] != (uint8_t)s[i] ||
            (wide && b[p + i * 2u + 1] != 0)) return false;
    return wide ? (p + n * 2u < len && b[p + n * 2u] == 0 && b[p + n * 2u + 1] == 0)
                : (p + n < len && b[p + n] == 0);
}
static uint32_t le32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}
static uint64_t le64(const uint8_t *p)
{
    return (uint64_t)le32(p) | ((uint64_t)le32(p + 4) << 32);
}
static const char *const legacy_levels[] = {"Citadel1_Shrine", "Wilder", "Cave"};

static uint32_t fnv1a32(const uint8_t *p, size_t n)
{
    uint32_t hash = 0x811c9dc5u;
    for (size_t i = 0; i < n; ++i) hash = (hash ^ p[i]) * 0x01000193u;
    return hash;
}

static bool binary_hero(const uint8_t *v, unsigned cid, size_t p, imported *d, tod_orig_save_report *r)
{
    if (cid >= 7) return error(r, TOD_ORIG_SAVE_ERR_RANGE, p, "Invalid hero class.");
    hero_record *h = &d->heroes[cid];
    if (h->mask) return error(r, TOD_ORIG_SAVE_ERR_DUPLICATE, p, "Duplicate hero record.");
    for (size_t k = 0; k < 7; ++k) {
        uint32_t value = le32(v + 4*k);
        if (value > 10000000u) return error(r, TOD_ORIG_SAVE_ERR_RANGE, p, "Invalid hero record.");
        h->v[k] = (int32_t)value;
    }
    h->mask = 127;
    d->hero_offset[cid] = p;
    return valid_hero(h) || error(r, TOD_ORIG_SAVE_ERR_RANGE, p, "Invalid hero record.");
}

static bool parse_binary_tlv(const uint8_t *b, size_t len, imported *d, tod_orig_save_report *r)
{
    uint32_t payload_len = le32(b + 8), stored_hash = le32(b + 12);
    if ((size_t)payload_len > len - 16u)
        return error(r, TOD_ORIG_SAVE_ERR_TRUNCATED, 8, "Truncated TODB0001 payload.");
    if ((size_t)payload_len < len - 16u)
        return error(r, TOD_ORIG_SAVE_ERR_SYNTAX, 16u + (size_t)payload_len, "Unexpected trailing data in TODB0001 save.");
    if (fnv1a32(b + 16, payload_len) != stored_hash)
        return error(r, TOD_ORIG_SAVE_ERR_SYNTAX, 12, "Corrupted TODB0001 checksum.");

    size_t p = 16;
    while (p < len) {
        if (len - p < 3) goto truncated;
        uint8_t tag = b[p];
        uint16_t rlen = (uint16_t)(b[p + 1] | ((uint16_t)b[p + 2] << 8));
        if (len - p - 3 < rlen) goto truncated;
        const uint8_t *v = b + p + 3;
        switch (tag) {
        case TOD_ORIG_BIN_LEVEL:
        case TOD_ORIG_BIN_CLAN: {
            bool level = tag == TOD_ORIG_BIN_LEVEL;
            char buf[sizeof d->level];
            if (!rlen || rlen >= (level ? sizeof d->level : sizeof d->clan)) goto range;
            for (size_t k = 0; k < rlen; ++k)
                if (v[k] < 0x20 || v[k] > 0x7e) goto range;
            memcpy(buf, v, rlen);
            buf[rlen] = 0;
            if (level) {
                if (d->clan_mask & 2) {
                    if (strcmp(d->level, buf))
                        return error(r, TOD_ORIG_SAVE_ERR_CONFLICT, p, "Conflicting level records.");
                    goto duplicate;
                }
                memcpy(d->level, buf, rlen + 1u);
                d->clan_mask |= 2;
                d->explicit_level = true;
                d->level_offset = p;
            } else {
                if (d->clan_mask & 1) goto duplicate;
                memcpy(d->clan, buf, rlen + 1u);
                d->clan_mask |= 1;
            }
            break;
        }
        case TOD_ORIG_BIN_GOLD: {
            if (rlen != 4) goto syntax;
            if (d->clan_mask & 4) goto duplicate;
            uint32_t gold = le32(v);
            if (gold > 10000000u) goto range;
            d->gold = (int32_t)gold;
            d->clan_mask |= 4;
            break;
        }
        case TOD_ORIG_BIN_HERO:
            if (rlen != 29) goto syntax;
            if (!binary_hero(v + 1, v[0], p, d, r)) return false;
            break;
        case TOD_ORIG_BIN_QUEST: {
            if (rlen != 16) goto syntax;
            uint32_t id = le32(v), st = le32(v + 4), prog = le32(v + 8), obj = le32(v + 12);
            if (id >= 12 || st > 2 || prog > 10000 || obj > 65535) goto range;
            if (d->quest_mask & (1u << id)) goto duplicate;
            d->status[id] = st;
            d->progress[id] = prog;
            d->obj[id] = obj;
            d->quest_mask |= 1u << id;
            d->quest_fields[id] = 3;
            d->quest_offset[id] = p;
            if (id == 11) d->quest12_offset = p;
            break;
        }
        case TOD_ORIG_BIN_CAMPAIGN:
            if (rlen != 12) goto syntax;
            if (d->campaign_mask) goto duplicate;
            for (size_t k = 0; k < 3; ++k) {
                d->campaign[k] = le32(v + 4*k);
                if (d->campaign[k] > (k == 2 ? 999u : 1u)) goto range;
            }
            d->campaign_mask = 7;
            d->victory_offset = d->ng_offset = d->cycle_offset = p;
            break;
        case TOD_ORIG_BIN_WORLD:
            if (rlen != 24) goto syntax;
            if (d->world_mask) goto duplicate;
            for (size_t k = 0; k < 6; ++k) {
                d->world[k] = le32(v + 4*k);
                if (d->world[k] > (k < 2 ? 10000000u : 100000000u)) goto range;
            }
            d->world_mask = 0x3fu;
            break;
        case TOD_ORIG_BIN_DOORS:
            if (rlen != 64) goto syntax;
            if (d->door_mask) goto duplicate;
            for (size_t k = 0; k < 8; ++k) d->doors[k] = le64(v + 8*k);
            d->door_mask = 0xffu;
            break;
        default: goto syntax;
        }
        p += 3u + rlen;
    }
    return finish(d, r, len, false);
truncated:
    return error(r, TOD_ORIG_SAVE_ERR_TRUNCATED, p, "Truncated binary record.");
syntax:
    return error(r, TOD_ORIG_SAVE_ERR_SYNTAX, p, "Invalid binary tag or record length.");
duplicate:
    return error(r, TOD_ORIG_SAVE_ERR_DUPLICATE, p, "Duplicate binary record.");
range:
    return error(r, TOD_ORIG_SAVE_ERR_RANGE, p, "Invalid binary record value.");
}

static bool parse_binary_legacy(const uint8_t *b, size_t len, imported *d, tod_orig_save_report *r)
{
    for (size_t p = 0; p < len; ++p) {
        if (!b[p]) continue;
        size_t consumed = 0;
        for (size_t step = 1; step <= 2 && !consumed; ++step) {
            for (size_t i = 0; i < sizeof legacy_levels / sizeof legacy_levels[0]; ++i) {
                const char *name = legacy_levels[i];
                if (!match_string(b, len, p, name, step == 2)) continue;
                if ((d->clan_mask & 2) && strcmp(d->level, name))
                    return error(r, TOD_ORIG_SAVE_ERR_CONFLICT, p, "Conflicting level records.");
                copy_field(d->level, sizeof d->level, name);
                d->clan_mask |= 2;
                d->level_offset = p;
                consumed = (strlen(name) + 1) * step;
                break;
            }
            for (unsigned i = 0; i < 7 && !consumed; ++i) {
                if (!match_string(b, len, p, classes[i], step == 2)) continue;
                size_t n = (strlen(classes[i]) + 1) * step;
                if (len - p - n < 28)
                    return error(r, TOD_ORIG_SAVE_ERR_TRUNCATED, p, "Truncated hero record.");
                if (!binary_hero(b + p + n, i, p, d, r)) return false;
                consumed = n + 28;
            }
        }
        if (consumed) p += consumed - 1;
    }
    return finish(d, r, len, false);
}

static bool parse_binary(const uint8_t *b, size_t len, imported *d, tod_orig_save_report *r)
{
    if (!memcmp(b, "TODB0001", 8))
        return parse_binary_tlv(b, len, d, r);
    return parse_binary_legacy(b, len, d, r);
}

static tod_game_hero *find_hero(tod_game *g, const char *name, size_t *index)
{
    for (size_t i = 0; i < TOD_GAME_ROSTER_MAX; ++i) {
        tod_game_hero *h = i < TOD_GAME_PARTY ? &g->party[i] : &g->reserves[i - TOD_GAME_PARTY];
        if (!strcmp(h->id, name)) {
            *index = i;
            return h;
        }
    }
    return NULL;
}

static void free_level_geometry(tod_game *g)
{
    tod_world_walk_free(&g->walk);
    tod_world_stripped_free(&g->stripped);
    tod_world_lex_free(&g->lex);
}

bool tod_orig_save_import_buf(const uint8_t *buf, size_t len, tod_game *dst,
                              tod_orig_save_report *report)
{
    tod_orig_save_report result = {0};
    imported data = {0};
    tod_game_hero *heroes[7];
    size_t indices[7] = {0};
    if (!buf || !dst) {
        error(&result, TOD_ORIG_SAVE_ERR_ARGS, 0, "Invalid arguments.");
        goto fail;
    }
    if (len > TOD_ORIG_SAVE_MAX_BYTES) {
        error(&result, TOD_ORIG_SAVE_ERR_SIZE, len, "Invalid save size.");
        goto fail;
    }
    if (len >= 4 && !memcmp(buf, "TODS", 4)) {
        error(&result, TOD_ORIG_SAVE_ERR_NATIVE_FORMAT, 0, "Native TODS save; use the native save loader.");
        goto fail;
    }
    const bool todb = len >= 8 && !memcmp(buf, "TODB0001", 8);
    if (todb) {
        result.is_binary = true;
        if (len < 16) {
            error(&result, TOD_ORIG_SAVE_ERR_TRUNCATED, len, "Truncated TODB0001 header.");
            goto fail;
        }
    } else if (len < 32) {
        error(&result, TOD_ORIG_SAVE_ERR_SIZE, len, "Invalid save size.");
        goto fail;
    }
    result.is_binary = todb || memchr(buf, 0, len) != NULL;
    if (!(result.is_binary ? parse_binary(buf, len, &data, &result)
                           : parse_text(buf, len, &data, &result))) goto fail;
    static const uint16_t allowed_obj[12]  = {3, 3, 3, 0, 3, 0, 0, 3, 0, 0, 0, 1};
    static const uint16_t required_obj[12] = {3, 3, 3, 0, 3, 0, 0, 3, 0, 0, 0, 1};
    for (int i = 0; i < 12; ++i) {
        if (!(data.quest_mask & (1u << i))) continue;
        const tod_quest_def *def = tod_quest_get_def((size_t)i);
        const bool reset = data.status[i] == TOD_QSTAT_AVAILABLE ||
            (data.status[i] == TOD_QSTAT_ACTIVE && dst->quests.status[i] == TOD_QSTAT_DONE);
        const uint32_t eff_prog = data.quest_fields[i] >= 2 ? data.progress[i] :
                                  (reset ? 0 : dst->quests.progress[i]);
        const uint32_t eff_obj = data.quest_fields[i] >= 3 ? data.obj[i] :
                                 (reset ? 0 : dst->quests.obj_mask[i]);
        const bool pure_objective = required_obj[i] != 0;
        const char *conflict = NULL;
        if (eff_obj & ~(uint32_t)allowed_obj[i]) {
            conflict = "Quest has unknown objective bits.";
        } else if (data.status[i] == TOD_QSTAT_AVAILABLE) {
            if (eff_prog || eff_obj) conflict = "Available quest cannot have progress or objectives.";
        } else if (data.status[i] == TOD_QSTAT_DONE) {
            if (eff_prog < def->goal || (pure_objective && eff_prog != def->goal))
                conflict = "Completed quest progress is inconsistent with its goal.";
            else if ((eff_obj & required_obj[i]) != required_obj[i])
                conflict = "Completed quest is missing required objective bits.";
        } else if (data.status[i] == TOD_QSTAT_ACTIVE) {
            const uint32_t bits = (eff_obj & 1u) + ((eff_obj >> 1) & 1u);
            if (eff_prog >= def->goal)
                conflict = "Active quest has reached its goal.";
            else if (pure_objective && eff_prog != bits)
                conflict = "Active quest progress is inconsistent with its objectives.";
        }
        if (conflict) {
            error(&result, TOD_ORIG_SAVE_ERR_CONFLICT, data.quest_offset[i], conflict);
            goto fail;
        }
        data.progress[i] = eff_prog;
        data.obj[i] = eff_obj;
    }
    const bool eff_sq12_done = (data.quest_mask & (1u << 11))
        ? data.status[11] == TOD_QSTAT_DONE : dst->quests.status[11] == TOD_QSTAT_DONE;
    const bool won = (data.quest_mask & (1u << 11)) && eff_sq12_done;
    const bool eff_victory = won || (data.campaign_mask & 1u)
        ? data.campaign[0] != 0 : dst->quests.campaign_victory;
    const bool eff_ng = won || (data.campaign_mask & 2u)
        ? data.campaign[1] != 0 : dst->quests.ng_plus_unlocked;
    const uint32_t eff_cycle = (data.campaign_mask & 4u) ? data.campaign[2] : dst->quests.ng_plus_cycle;
    if ((data.quest_mask & (1u << 11)) || data.campaign_mask) {
        const size_t fallback_off = (data.campaign_mask & 4u) ? data.cycle_offset :
                                    (data.quest_mask & (1u << 11)) ? data.quest12_offset :
                                    (data.campaign_mask & 2u) ? data.ng_offset : data.victory_offset;
        if (eff_sq12_done && (!eff_victory || !eff_ng)) {
            error(&result, TOD_ORIG_SAVE_ERR_CONFLICT,
                  (!eff_victory && (data.campaign_mask & 1u)) ? data.victory_offset :
                  (!eff_ng && (data.campaign_mask & 2u)) ? data.ng_offset :
                  (data.quest_mask & (1u << 11)) ? data.quest12_offset : fallback_off,
                  "Completed SQ12 requires campaign victory and NG+ unlock.");
            goto fail;
        }
        if (!eff_victory && eff_ng) {
            error(&result, TOD_ORIG_SAVE_ERR_CONFLICT,
                  (data.campaign_mask & 2u) ? data.ng_offset :
                  (data.campaign_mask & 1u) ? data.victory_offset : fallback_off,
                  "NG+ unlock requires campaign victory.");
            goto fail;
        }
        if (eff_cycle && (!eff_victory || !eff_ng)) {
            error(&result, TOD_ORIG_SAVE_ERR_CONFLICT,
                  (data.campaign_mask & 4u) ? data.cycle_offset :
                  (!eff_ng && (data.campaign_mask & 2u)) ? data.ng_offset :
                  (data.campaign_mask & 1u) ? data.victory_offset : fallback_off,
                  "A positive NG+ cycle requires campaign victory and NG+ unlock.");
            goto fail;
        }
    }
    for (int i = 0; i < 7; ++i) {
        heroes[i] = find_hero(dst, classes[i], &indices[i]);
        if (data.heroes[i].mask && !heroes[i]) {
            char msg[64];
            snprintf(msg, sizeof msg, "Required hero %s is unavailable.", classes[i]);
            error(&result, TOD_ORIG_SAVE_ERR_CONFLICT, data.hero_offset[i], msg);
            goto fail;
        }
    }
    bool level_matches = (dst->level_loaded || (!dst->has_vfs && !dst->has_ini)) && !strcmp(dst->level_name, data.level);
    if (dst->has_vfs && dst->has_ini) {
        const tod_world_level_info *li = tod_world_ini_find(&dst->world_ini, data.level);
        level_matches = li != NULL || (dst->level_loaded && level_matches);
        if (!level_matches && (!result.is_binary || data.explicit_level)) {
            error(&result, TOD_ORIG_SAVE_ERR_UNKNOWN_LEVEL, data.level_offset, "Unknown level.");
            goto fail;
        }
        if (li && (!dst->level_loaded || strcmp(dst->level_name, li->level_name))) {
            tod_game *staged = malloc(sizeof *staged);
            if (!staged) {
                error(&result, TOD_ORIG_SAVE_ERR_IO, data.level_offset, "Out of memory.");
                goto fail;
            }
            /* Borrow the VFS and INI, but isolate all level-owned storage. */
            *staged = *dst;
            staged->visited = NULL;
            staged->visited_count = 0;
            if (dst->visited && dst->visited_count > 0) {
                staged->visited = calloc(TOD_GAME_MAX_VISITED, sizeof *staged->visited);
                if (!staged->visited) {
                    free(staged);
                    error(&result, TOD_ORIG_SAVE_ERR_IO, data.level_offset, "Out of memory.");
                    goto fail;
                }
                memcpy(staged->visited, dst->visited, TOD_GAME_MAX_VISITED * sizeof *staged->visited);
                staged->visited_count = dst->visited_count;
            }
            /* Keep level_loaded so the loader snapshots the outgoing level. */
            staged->lex = (tod_world_lex){0};
            staged->stripped = (tod_world_stripped){0};
            staged->walk = (tod_world_walk){0};
            staged->has_walk = false;
            if (tod_game_change_level(staged, li->level_name, NULL) != 0) {
                free_level_geometry(staged);
                free(staged->visited);
                free(staged);
                error(&result, TOD_ORIG_SAVE_ERR_LEVEL_LOAD, data.level_offset, "Unable to load level.");
                goto fail;
            }
            free_level_geometry(dst);
            free(dst->visited);
            *dst = *staged;
            free(staged);
            for (int i = 0; i < 7; ++i)
                heroes[i] = find_hero(dst, classes[i], &indices[i]);
        }
        if (li) copy_field(data.level, sizeof data.level, li->level_name);
    }
    if (!level_matches) result.unsupported_sections |= TOD_ORIG_UNMAPPED_WORLD;

    for (int i = 0; i < 7; ++i) {
        if (!data.heroes[i].mask) continue;
        tod_game_hero *h = heroes[i];
        const int32_t *v = data.heroes[i].v;
        h->level = v[0];
        h->hp = v[1];
        h->ki = v[2];
        h->str = v[3];
        h->dex = v[4];
        h->vit = v[5];
        h->charisma = v[6];
        if (h->max_hp < h->hp) h->max_hp = h->hp;
        if (h->max_ki < h->ki) h->max_ki = h->ki;
        if (h->ki_max_cap < h->max_ki) h->ki_max_cap = h->max_ki;
        if (h->str_max < h->str) h->str_max = h->str;
        if (h->dex_max < h->dex) h->dex_max = h->dex;
        if (h->vit_max < h->vit) h->vit_max = h->vit;
        if (h->cha_max < h->charisma) h->cha_max = h->charisma;
        h->alive = h->hp > 0;
        tod_game_recompute_hero_gear(dst, indices[i]);
        ++result.heroes_imported;
    }
    if (data.clan_mask & 1) copy_field(dst->clan_name, sizeof dst->clan_name, data.clan);
    else result.unsupported_sections |= TOD_ORIG_UNMAPPED_CLAN;
    if (data.clan_mask & 4) {
        dst->gold = data.gold;
        result.gold_imported = true;
    } else result.unsupported_sections |= TOD_ORIG_UNMAPPED_GOLD;
    bool quests_complete = data.quest_mask == 0xfffu && data.campaign_mask == 7u;
    if (data.quest_mask || data.campaign_mask) {
        for (int i = 0; i < 12; ++i) {
            if (!(data.quest_mask & (1u << i))) continue;
            dst->quests.status[i] = (tod_quest_status)data.status[i];
            dst->quests.progress[i] = data.progress[i];
            dst->quests.obj_mask[i] = (uint16_t)data.obj[i];
            if (data.quest_fields[i] != 3) quests_complete = false;
            ++result.quests_imported;
        }
        if (won || (data.campaign_mask & 1u)) dst->quests.campaign_victory = eff_victory;
        if (won || (data.campaign_mask & 2u)) dst->quests.ng_plus_unlocked = eff_ng;
        if (data.campaign_mask & 4u) dst->quests.ng_plus_cycle = eff_cycle;
    }
    if (!quests_complete)
        result.unsupported_sections |= TOD_ORIG_UNMAPPED_QUESTS;
    result.world_imported = data.world_mask || (data.door_mask && level_matches);
    if (result.world_imported) {
        if (data.world_mask & 1u) dst->kills = data.world[0];
        if (data.world_mask & 2u) dst->transitions = data.world[1];
        if (data.world_mask & 4u) dst->health_potions = (int32_t)data.world[2];
        if (data.world_mask & 8u) dst->ki_potions = (int32_t)data.world[3];
        if (data.world_mask & 16u) dst->antidote_potions = (int32_t)data.world[4];
        if (data.world_mask & 32u) dst->restorative_potions = (int32_t)data.world[5];
        for (int k = 0; k < 8; ++k)
            if (level_matches && (data.door_mask & (1u << k))) dst->emlt_opened[k] = data.doors[k];
    }
    if (data.world_mask != 0x3fu || data.door_mask != 0xffu)
        result.unsupported_sections |= TOD_ORIG_UNMAPPED_WORLD;

    copy_field(result.clan_name, sizeof result.clan_name, data.clan);
    copy_field(result.level_name, sizeof result.level_name, data.level);
    result.gold = dst->gold;
    result.status = TOD_ORIG_SAVE_OK;
    unsigned missing = result.unsupported_sections;
    snprintf(result.summary, sizeof result.summary,
             "Imported %s save: %u heroes, gold=%s, quests=%u, world=%s; %s%s%s%s%s",
             result.is_binary ? "binary" : "text", (unsigned)result.heroes_imported,
             result.gold_imported ? "yes" : "no", (unsigned)result.quests_imported,
             result.world_imported ? "yes" : "no", missing ? "unmapped:" : "complete",
             missing & TOD_ORIG_UNMAPPED_CLAN ? " clan" : "",
             missing & TOD_ORIG_UNMAPPED_GOLD ? " gold" : "",
             missing & TOD_ORIG_UNMAPPED_QUESTS ? " quests" : "",
             missing & TOD_ORIG_UNMAPPED_WORLD ? " world" : "");
    if (report) *report = result;
    return true;
fail:
    if (report) *report = result;
    return false;
}

bool tod_orig_save_import_file(const char *path, tod_game *dst, tod_orig_save_report *report)
{
    uint8_t *buf = NULL;
    size_t len = 0;
    tod_orig_save_report result = {0};
    bool ok;
    if (!path || !*path || !dst)
        ok = error(&result, TOD_ORIG_SAVE_ERR_ARGS, 0, "Invalid arguments.");
    else if (tod_platform_read_file(path, TOD_ORIG_SAVE_MAX_BYTES, &buf, &len) != 0)
        ok = error(&result, TOD_ORIG_SAVE_ERR_IO, 0, "Unable to read original save.");
    else {
        ok = tod_orig_save_import_buf(buf, len, dst, &result);
        free(buf);
    }
    if (report) *report = result;
    return ok;
}
