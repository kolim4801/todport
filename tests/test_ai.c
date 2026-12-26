/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "ai/ai.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define CHECK(x) do { if (!(x)) { fprintf(stderr, "check failed: %s:%d: %s\n", __FILE__, __LINE__, #x); return 1; } } while (0)
int main(void) {
    int32_t x[4],y[4];
    for (int i=0;i<4;++i) tod_ai_formation_offset((tod_ai_formation)i,1,0,&x[i],&y[i]);
    for (int i=0;i<4;++i) for (int j=i+1;j<4;++j) CHECK(x[i]!=x[j] || y[i]!=y[j]);
    tod_game *g=malloc(sizeof *g); CHECK(g); tod_game_init_synthetic(g,1,800,600); tod_ai_attach(g);
    for (size_t i=0;i<TOD_GAME_PARTY;++i) g->party[i].alive=false;
    g->party[0].alive=true; g->party[1].alive=true; g->active_hero=0;
    g->party[0].x=200*65536; g->party[0].y=200*65536; g->party[1].x=200*65536; g->party[1].y=200*65536;
    g->actor_count=1; tod_game_actor *a=&g->actors[0]; a->active=true; a->alive=true; a->hostile=true; a->hp=a->max_hp=100; a->x=350*65536; a->y=200*65536;
    g->ai.stance=TOD_STANCE_HOLD; g->party[1].anim=TOD_ANIM_RUN; g->party[1].anim_tick=3;
    tod_ai_tick(g); CHECK(g->party[1].x==200*65536 && g->party[1].y==200*65536 && g->party[1].anim==TOD_ANIM_NEUTRAL && g->party[1].anim_tick==0);
    g->ai.stance=TOD_STANCE_AGGRESSIVE; g->party[1].is_ranged=false; g->party[1].facing=0;
    tod_ai_tick(g); CHECK(g->party[1].x>200*65536 && g->party[1].facing==tod_anim_dir8_from_screen_delta(1,0,0));
    tod_game_hero *h=&g->party[1];
    h->x=200*65536; h->y=200*65536; h->is_ranged=true; h->range_px=100;
    h->status.freeze_ticks=1; tod_ai_tick(g); CHECK(h->x==200*65536); h->status.freeze_ticks=0;
    h->status.terror_ticks=1; tod_ai_tick(g); CHECK(h->x==200*65536); h->status.terror_ticks=0;
    h->hit_stun=1; tod_ai_tick(g); CHECK(h->x==200*65536); h->hit_stun=0;
    h->anim=TOD_ANIM_ATTACK; tod_ai_tick(g); CHECK(h->x==200*65536); h->anim=TOD_ANIM_NEUTRAL;
    tod_ai_tick(g); CHECK(h->x>200*65536);
    h->x=270*65536; h->anim_tick=3; tod_ai_tick(g); CHECK(h->x==270*65536 && h->target_actor==0 && h->anim==TOD_ANIM_NEUTRAL && h->anim_tick==0);
    h->x=300*65536; tod_ai_tick(g); CHECK(h->x<300*65536);
    h->x=200*65536; h->y=200*65536; h->hp=1; h->max_hp=100;
    g->ai.params[TOD_STANCE_AGGRESSIVE].injured_hp_pct=50; g->tick=1;
    h->target_x=350; h->target_y=200; h->path_len=1; h->path_idx=0;
    h->path[0].x=350; h->path[0].y=200;
    tod_ai_tick(g); CHECK(h->x<200*65536 && h->path_len==0 && h->target_x==50 && h->target_y==200);
    h->hp=h->max_hp;
    h->x=420*65536; h->y=440*65536; g->party[0].x=h->x; g->party[0].y=h->y;
    a->x=740*65536; a->y=440*65536; h->range_px=400;
    g->ai.params[TOD_STANCE_AGGRESSIVE].max_enemy_px=1000;
    g->ai.params[TOD_STANCE_AGGRESSIVE].max_follow_px=1000;
    CHECK(!tod_game_segment_open(g,h->x,h->y,a->x,a->y));
    for (int i=0;i<300 && !tod_game_segment_open(g,h->x,h->y,a->x,a->y);++i) { ++g->tick; tod_ai_tick(g); }
    CHECK(tod_game_segment_open(g,h->x,h->y,a->x,a->y));
    h->x=200*65536; h->y=200*65536; g->party[0].x=h->x; g->party[0].y=h->y;
    a->x=350*65536; a->y=200*65536; h->path_len=h->path_idx=0; h->anim=TOD_ANIM_NEUTRAL;
    g->walk.width=g->walk.height=100; g->walk.grid_bytes=1250;
    g->walk.grid=calloc(g->walk.grid_bytes,1); CHECK(g->walk.grid);
    g->stripped.uv_bbox[0]=-100; g->stripped.uv_bbox[3]=100; g->has_walk=true;
    g->level_loaded=true; g->party[1].alive=false;
    CHECK(tod_game_segment_open(g,a->x,a->y,h->x,h->y));
    const char *casters[] = {"SpiderWitch", "Monk"};
    const tod_element elements[] = {TOD_ELEM_WATER, TOD_ELEM_LIGHTNING};
    for (size_t j=0;j<2;++j) {
        a->display_name[0]='\0'; memset(g->projs,0,sizeof g->projs); snprintf(a->id,sizeof a->id,"%s",casters[j]);
        a->spell_cd=a->attack_cd=0; tod_ai_tick(g);
        bool found=false;
        for (size_t i=0;i<TOD_GAME_MAX_PROJ;++i) {
            const tod_game_proj *p=&g->projs[i];
            if (p->active && !p->from_party && p->element==elements[j]) found=true;
        }
        CHECK(found);
    }
    g->level_loaded=false; g->party[1].alive=true; memset(g->projs,0,sizeof g->projs); a->spell_cd=0;
    g->party[1].spell_cd=0; g->party[1].ki=g->party[1].max_ki=100; g->party[1].spell_lvl[TOD_SPELL_FIRE_BALL]=1;
    snprintf(g->party[1].id,sizeof g->party[1].id,"Wizard"); tod_ai_tick(g); CHECK(g->party[1].spell_cd>0);
    snprintf(a->id,sizeof a->id,"Warlord"); a->hp=70; tod_ai_tick(g); CHECK(a->boss_phase==1);
    size_t count=0; for (size_t i=0;i<TOD_GAME_MAX_PROJ;++i) if (g->projs[i].active && !g->projs[i].from_party) ++count; CHECK(count>=4);
    a->hp=35; tod_ai_tick(g); CHECK(a->boss_phase==2 && a->spell_cd==60);
    g->ai.stance=TOD_STANCE_DEFENSIVE; g->ai.formation=TOD_FORM_SPREAD;
    uint8_t *buf=NULL; size_t len=0; CHECK(tod_game_save_encode(g,&buf,&len)==0);
    g->ai.stance=TOD_STANCE_HOLD; a->boss_phase=0; CHECK(tod_game_save_decode(g,buf,len)==0);
    CHECK(g->ai.stance==TOD_STANCE_DEFENSIVE && g->ai.formation==TOD_FORM_SPREAD && g->actors[0].boss_phase==2 && g->ai_hook==tod_ai_tick);
    free(buf); tod_game_shutdown(g); free(g); return 0;
}
