/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "ai/ai.h"
#include "fmt/xml_bin.h"
#include <ctype.h>
#include <limits.h>
#include <stdio.h>
#include <string.h>

enum { FP = 65536 };
const char *tod_ai_component(void) { return "ai"; }
const char *tod_ai_stance_name(tod_ai_stance s) {
    static const char *const n[] = {"Aggressive", "Neutral", "Defensive", "Hold"};
    return (unsigned)s < TOD_STANCE_COUNT ? n[s] : "Unknown";
}
const char *tod_ai_formation_name(tod_ai_formation f) {
    static const char *const n[] = {"Wedge", "Line", "Box", "Spread"};
    return (unsigned)f < TOD_FORM_COUNT ? n[f] : "Unknown";
}
static bool contains(const char *s, const char *word) {
    for (; *s; ++s) {
        size_t i = 0;
        while (word[i] && s[i] && tolower((unsigned char)s[i]) == tolower((unsigned char)word[i])) ++i;
        if (!word[i]) return true;
    }
    return false;
}
static bool named(const char *id, const char *name, const char *word) {
    return contains(id, word) || contains(name, word);
}
static tod_element monster_spell_element(const tod_game_actor *a) {
    const char *id=a->id, *n=a->display_name;
    if (named(id,n,"Spider")) return contains(id,"Fire") ? TOD_ELEM_FIRE : TOD_ELEM_WATER;
    if (named(id,n,"FemaleNinja") || named(id,n,"Kunoichi")) {
        if (contains(id,"Earth")) return TOD_ELEM_EARTH;
        if (contains(id,"Fire")) return TOD_ELEM_FIRE;
        return TOD_ELEM_LIGHTNING;
    }
    if (named(id,n,"Wizard") || named(id,n,"Sorcerer")) return TOD_ELEM_FIRE;
    if (named(id,n,"Monk")) return TOD_ELEM_LIGHTNING;
    if (named(id,n,"Dragon")) {
        if (contains(id,"Earth")) return TOD_ELEM_EARTH;
        if (contains(id,"Water")) return TOD_ELEM_WATER;
        if (contains(id,"Lightning")) return TOD_ELEM_LIGHTNING;
        return TOD_ELEM_FIRE;
    }
    if (named(id,n,"DarkWarlord") || named(id,n,"Zanshin")) return TOD_ELEM_DARK;
    return TOD_ELEM_PHYSICAL;
}
tod_ai_archetype tod_ai_classify_actor(const tod_game_actor *a) {
    if (!a) return TOD_AI_ARCH_MELEE;
    const char *id = a->id, *n = a->display_name;
    if (a->elite_tier >= 2 || named(id,n,"Warlord") || named(id,n,"Zanshin") || named(id,n,"Commander") || named(id,n,"General") || named(id,n,"Dragon")) return TOD_AI_ARCH_BOSS;
    if (named(id,n,"Wizard") || named(id,n,"Witch") || named(id,n,"Monk") || named(id,n,"Priest") || named(id,n,"Shaman")) return TOD_AI_ARCH_CASTER;
    if (named(id,n,"Archer") || named(id,n,"Bow") || named(id,n,"Ninja") || named(id,n,"Sniper")) return TOD_AI_ARCH_RANGED;
    return TOD_AI_ARCH_MELEE;
}
void tod_ai_load_tactics_vfs(tod_game *g) {
    if (!g || !g->has_vfs || !g->vfs) return;
    tod_xml_doc *doc = NULL;
    if (tod_xml_bin_load_vfs(g->vfs, "Config/Characters/AI/Tactics.xml.bin", &doc) != TOD_XML_BIN_OK) return;
    for (size_t i = 0; i < tod_xml_doc_node_count(doc); ++i) {
        const char *name = tod_xml_node_name(doc, (uint32_t)i);
        for (int s = 0; s < 3; ++s) {
            if (!name || strcmp(name, tod_ai_stance_name((tod_ai_stance)s))) continue;
            const char *const fields[] = {"MaxDistanceFromBasePos", "MaxEnemyDistance", "InjuredHealthPercent", "MinManaPercent"};
            tod_tactic_params *p = &g->ai.params[s];
            for (int j = 0; j < 4; ++j) {
                int32_t v; uint32_t child = tod_xml_node_find_child(doc, (uint32_t)i, fields[j]);
                bool ok = tod_xml_node_attr_i32(doc, (uint32_t)i, fields[j], &v);
                if (!ok && child != TOD_XML_BIN_NO_INDEX) ok = tod_xml_node_text_i32(doc, child, &v);
                if (!ok || v < 0) continue;
                if (j < 2 && v <= INT32_MAX / 32) { if (j == 0) p->max_follow_px = v * 32; else p->max_enemy_px = v * 32; }
                if (j == 2 && v <= 100) p->injured_hp_pct = (uint8_t)v;
                if (j == 3 && v <= 100) p->min_mana_pct = (uint8_t)v;
            }
        }
    }
    g->ai.tactics_loaded = true;
    tod_xml_doc_free(doc);
}
void tod_ai_formation_offset(tod_ai_formation form, size_t slot, uint8_t facing, int32_t *out_dx, int32_t *out_dy) {
    static const int16_t offsets[4][3][2] = {{{-40,40},{40,40},{0,80}},{{-48,48},{0,48},{48,48}},{{-40,64},{40,64},{40,104}},{{-96,48},{96,48},{0,128}}};
    static const int16_t cs[8] = {0,181,256,181,0,-181,-256,-181};
    static const int16_t sn[8] = {256,181,0,-181,-256,-181,0,181};
    if ((unsigned)form >= TOD_FORM_COUNT) form = TOD_FORM_WEDGE;
    size_t i = slot ? (slot - 1) % 3 : 0; int32_t x = offsets[form][i][0], y = offsets[form][i][1];
    unsigned f = facing & 7u;
    if (out_dx) *out_dx = (x * sn[f] - y * cs[f]) / 256;
    if (out_dy) *out_dy = (x * cs[f] + y * sn[f]) / 256;
}
static bool valid_pos(int64_t x, int64_t y) {
    return x >= (int64_t)INT32_MIN * FP && x <= (int64_t)INT32_MAX * FP &&
           y >= (int64_t)INT32_MIN * FP && y <= (int64_t)INT32_MAX * FP;
}
static bool step_toward(tod_game *g, tod_game_hero *h, int64_t x, int64_t y) {
    if (!valid_pos(x,y) || !valid_pos(h->x,h->y)) return false;
    uint32_t d = tod_game_dist_px(h->x,h->y,x,y);
    if (!d || h->speed_px <= 0) return false;
    int64_t dx = x-h->x, dy = y-h->y; int64_t speed = h->speed_px;
    if ((uint64_t)speed > d) speed = d;
    if (dx > INT64_MAX / speed || dx < INT64_MIN / speed ||
        dy > INT64_MAX / speed || dy < INT64_MIN / speed) return false;
    int64_t old_x = h->x, old_y = h->y;
    if (!tod_game_step_pos(g,&h->x,&h->y,dx * speed / d,dy * speed / d)) return false;
    int64_t sx = h->x - old_x, sy = h->y - old_y;
    h->facing = tod_anim_dir8_from_screen_delta(sx,sy,h->facing);
    return true;
}
static void move(tod_game *g, tod_game_hero *h, int64_t x, int64_t y) {
    if (!valid_pos(x,y) || !valid_pos(h->x,h->y) || h->speed_px <= 0) return;
    int32_t gx = (int32_t)(x / FP), gy = (int32_t)(y / FP);
    int64_t dx = (int64_t)gx - h->target_x, dy = (int64_t)gy - h->target_y;
    if (h->path_len > h->path_idx && (dx > 24 || dx < -24 || dy > 24 || dy < -24)) {
        h->path_len = h->path_idx = 0;
        h->target_x = gx; h->target_y = gy;
    }
    if (h->path_idx >= h->path_len && step_toward(g,h,x,y)) {
        h->anim = TOD_ANIM_RUN;
        return;
    }
    if (h->path_idx >= h->path_len || (g->tick & 15u) == 0u) {
        size_t len = 0;
        h->path_len = h->path_idx = 0;
        h->target_x = gx; h->target_y = gy;
        if (tod_game_find_path(g,(int32_t)(h->x/FP),(int32_t)(h->y/FP),
                               gx,gy,
                               h->path,TOD_GAME_MAX_PATH,&len) == 0)
            h->path_len = (uint8_t)len;
    }
    while (h->path_idx < h->path_len) {
        int64_t wx = (int64_t)h->path[h->path_idx].x * FP;
        int64_t wy = (int64_t)h->path[h->path_idx].y * FP;
        if (tod_game_dist_px(h->x,h->y,wx,wy) == 0) { ++h->path_idx; continue; }
        if (step_toward(g,h,wx,wy)) {
            h->anim = TOD_ANIM_RUN;
            if (tod_game_dist_px(h->x,h->y,wx,wy) == 0) ++h->path_idx;
        } else h->path_len = h->path_idx = 0;
        break;
    }
}
static bool projectile(tod_game *g, const tod_game_actor *a, int64_t dx, int64_t dy, tod_element elem) {
    if (dx > INT64_MAX / (6*FP) || dx < INT64_MIN / (6*FP) ||
        dy > INT64_MAX / (6*FP) || dy < INT64_MIN / (6*FP)) return false;
    int64_t ax = dx < 0 ? -dx : dx, ay = dy < 0 ? -dy : dy, len = ax > ay ? ax : ay;
    if (!len) return false;
    for (size_t i=0;i<TOD_GAME_MAX_PROJ;++i) if (!g->projs[i].active) {
        g->projs[i] = (tod_game_proj){.active=true,.from_party=false,.x=a->x,.y=a->y,.vx=dx*(6*FP)/len,.vy=dy*(6*FP)/len,.damage=a->dmg_min > 0 ? a->dmg_min : 1,.ttl=90,.element=(uint8_t)elem}; return true;
    }
    return false;
}
static void burst(tod_game *g, tod_game_actor *a, int count, tod_element first) {
    static const int dirs[8][2]={{1,0},{1,1},{0,1},{-1,1},{-1,0},{-1,-1},{0,-1},{1,-1}};
    for (int i=0;i<count;++i) { int k=i*8/count; (void)projectile(g,a,dirs[k][0],dirs[k][1],i%2 ? TOD_ELEM_DARK : first); }
}
void tod_ai_tick(tod_game *g) {
    if (!g || g->active_hero >= TOD_GAME_PARTY) return;
    tod_game_hero *lead = &g->party[g->active_hero];
    if (!valid_pos(lead->x,lead->y)) return;
    size_t actor_count = g->actor_count < TOD_GAME_MAX_ACTORS ? g->actor_count : TOD_GAME_MAX_ACTORS;
    tod_ai_stance stance = (unsigned)g->ai.stance < TOD_STANCE_COUNT ? g->ai.stance : TOD_STANCE_NEUTRAL;
    tod_tactic_params *p = &g->ai.params[stance];
    for (size_t i=0;i<TOD_GAME_PARTY;++i) {
        tod_game_hero *h=&g->party[i];
        if (!h->alive || !valid_pos(h->x,h->y) || (g->coop_players > 1 ? i < g->coop_players : i == g->active_hero)) continue;
        int64_t old_x = h->x, old_y = h->y;
        if (h->status.freeze_ticks > 0 || h->status.terror_ticks > 0 || h->hit_stun > 0 || h->anim == TOD_ANIM_ATTACK) goto companion_done;
        tod_game_actor *enemy=NULL; uint32_t best=UINT32_MAX;
        for (size_t j=0;j<actor_count;++j) { tod_game_actor *a=&g->actors[j];
            if (!a->active || !a->alive || !a->hostile || !valid_pos(a->x,a->y)) continue;
            uint32_t d=tod_game_dist_px(h->x,h->y,a->x,a->y);
            if (d < best && tod_game_dist_px(lead->x,lead->y,a->x,a->y) <= (uint32_t)p->max_enemy_px) { enemy=a; best=d; }
        }
        bool injured=h->max_hp>0 && (int64_t)h->hp*100 < (int64_t)h->max_hp*p->injured_hp_pct;
        bool caster=contains(h->id,"Wizard") || contains(h->id,"Leader");
        if (injured && caster && h->spell_lvl[TOD_SPELL_HEAL]) (void)tod_spells_cast(g,i,TOD_SPELL_HEAL,(int32_t)(h->x/FP),(int32_t)(h->y/FP));
        h->target_actor = -1;
        if (enemy && (stance == TOD_STANCE_HOLD || tod_game_dist_px(lead->x,lead->y,enemy->x,enemy->y) <= (uint32_t)p->max_follow_px)) {
            bool los = tod_game_segment_open(g,h->x,h->y,enemy->x,enemy->y);
            if (caster && los && h->max_ki>0 && (int64_t)h->ki*100 >= (int64_t)h->max_ki*p->min_mana_pct && !h->spell_cd && best<=360) {
                for (int s=0;s<TOD_SPELL_COUNT;++s) if (h->spell_lvl[s] && (g->spells.defs[s].kind == TOD_SPELL_KIND_PROJ || g->spells.defs[s].kind == TOD_SPELL_KIND_CHAIN || g->spells.defs[s].kind == TOD_SPELL_KIND_AOE) && tod_spells_cast(g,i,(tod_spell_id)s,(int32_t)(enemy->x/FP),(int32_t)(enemy->y/FP))) break;
            }
            if (best <= (uint32_t)h->range_px && los) h->target_actor=(int32_t)(enemy-g->actors);
            if (h->anim == TOD_ANIM_ATTACK) goto companion_done;
            if (stance == TOD_STANCE_HOLD) goto companion_done;
            if (injured) move(g,h,lead->x + (h->x-enemy->x),lead->y + (h->y-enemy->y));
            else if (best > (uint32_t)h->range_px || !los) move(g,h,enemy->x,enemy->y);
            else if (h->is_ranged && best < 72) move(g,h,h->x+(h->x-enemy->x),h->y+(h->y-enemy->y));
            goto companion_done;
        }
        if (stance != TOD_STANCE_HOLD) { int32_t x,y; tod_ai_formation_offset(g->ai.formation,(i+TOD_GAME_PARTY-g->active_hero)%TOD_GAME_PARTY,lead->facing,&x,&y); move(g,h,lead->x+(int64_t)x*FP,lead->y+(int64_t)y*FP); }
companion_done:
        if (h->x == old_x && h->y == old_y && h->anim == TOD_ANIM_RUN) {
            h->anim = TOD_ANIM_NEUTRAL;
            h->anim_tick = 0;
        }
    }
    for (size_t i=0;i<actor_count;++i) {
        tod_game_actor *a=&g->actors[i]; if (!a->active || !a->alive || !a->hostile || !valid_pos(a->x,a->y) || a->status.freeze_ticks || a->status.terror_ticks) continue;
        tod_ai_archetype type=tod_ai_classify_actor(a);
        tod_element elem=monster_spell_element(a);
        bool retail_caster=g->level_loaded && elem!=TOD_ELEM_PHYSICAL;
        if (type==TOD_AI_ARCH_BOSS && a->max_hp>0) {
            char msg[96];
            if (a->boss_phase==0 && (int64_t)a->hp*100 <= (int64_t)a->max_hp*70) { a->boss_phase=1; snprintf(msg,sizeof msg,"%.48s enters Phase 2: Elemental Fury!",a->display_name[0]?a->display_name:a->id); tod_game_push_msg(g,msg); burst(g,a,4,TOD_ELEM_FIRE); if (a->speed_px<64) ++a->speed_px; }
            if (a->boss_phase==1 && (int64_t)a->hp*100 <= (int64_t)a->max_hp*35) { a->boss_phase=2; snprintf(msg,sizeof msg,"%.42s enters Final Phase: Dark Kanji Barrage!",a->display_name[0]?a->display_name:a->id); tod_game_push_msg(g,msg); burst(g,a,8,TOD_ELEM_LIGHTNING); a->spell_cd=60; }
        }
        if (retail_caster && !a->attack_cd && !a->spell_cd) {
            tod_game_hero *target=NULL; uint32_t best=361;
            for (size_t j=0;j<TOD_GAME_PARTY;++j) { tod_game_hero *h=&g->party[j]; if (!h->alive || !valid_pos(h->x,h->y)) continue; uint32_t d=tod_game_dist_px(a->x,a->y,h->x,h->y); if (d>=90 && d<best && tod_game_segment_open(g,a->x,a->y,h->x,h->y)) {best=d;target=h;} }
            if (target) {
                int64_t dx=target->x-a->x, dy=target->y-a->y;
                if (projectile(g,a,dx,dy,elem)) {
                    if (a->boss_phase && (named(a->id,a->display_name,"ScorpionDragon") || named(a->id,a->display_name,"DarkWarlord"))) {
                        (void)projectile(g,a,dx-dy/3,dy+dx/3,elem);
                        (void)projectile(g,a,dx+dy/3,dy-dx/3,elem);
                    }
                    a->spell_cd=60;
                }
            }
        } else if (!retail_caster && type!=TOD_AI_ARCH_BOSS && (type==TOD_AI_ARCH_RANGED || type==TOD_AI_ARCH_CASTER) && !a->spell_cd) {
            tod_game_hero *target=NULL; uint32_t best=301;
            for (size_t j=0;j<TOD_GAME_PARTY;++j) { tod_game_hero *h=&g->party[j]; if (!h->alive || !valid_pos(h->x,h->y)) continue; uint32_t d=tod_game_dist_px(a->x,a->y,h->x,h->y); if (d<best && tod_game_segment_open(g,a->x,a->y,h->x,h->y)) {best=d;target=h;} }
            if (target && projectile(g,a,target->x-a->x,target->y-a->y,type==TOD_AI_ARCH_CASTER?TOD_ELEM_FIRE:TOD_ELEM_PHYSICAL)) a->spell_cd=type==TOD_AI_ARCH_CASTER?60:45;
        }
    }
}
void tod_ai_attach(tod_game *g) { if (g) { tod_ai_load_tactics_vfs(g); g->ai_hook=tod_ai_tick; } }
