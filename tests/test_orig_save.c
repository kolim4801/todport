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
static size_t put32(uint8_t *b, size_t p, uint32_t v)
{ for (int i=0;i<4;++i) { b[p++]=(uint8_t)v; v>>=8; } return p; }
static size_t put64(uint8_t *b, size_t p, uint64_t v)
{ for (int i=0;i<8;++i) { b[p++]=(uint8_t)v; v>>=8; } return p; }
static size_t tag(uint8_t *b, size_t p, const char *s)
{ size_t n=strlen(s)+1; memcpy(b+p,s,n); return p+n; }

static size_t tlv_begin(uint8_t *b)
{
    memcpy(b, "TODB0001", 8);
    return 16;
}

static size_t tlv_rec(uint8_t *b, size_t p, uint8_t type, uint16_t len)
{
    b[p++] = type;
    b[p++] = (uint8_t)len;
    b[p++] = (uint8_t)(len >> 8);
    return p;
}

static void tlv_finish(uint8_t *b, size_t p)
{
    uint32_t hash = 0x811c9dc5u;
    for (size_t i = 16; i < p; ++i) hash = (hash ^ b[i]) * 0x01000193u;
    put32(b, 8, (uint32_t)(p - 16));
    put32(b, 12, hash);
}

static bool rejected(const uint8_t *b, size_t len, tod_game *g, const tod_game *before,
                     tod_orig_save_status status, size_t offset)
{
    tod_orig_save_report r;
    return !tod_orig_save_import_buf(b, len, g, &r) && r.is_binary &&
           r.status == status && r.error_offset == offset && !memcmp(before, g, sizeof *g);
}

static int test_complete_imports(void)
{
    int result=0; tod_game *g=calloc(1,sizeof *g), *loaded=calloc(1,sizeof *loaded), *before=malloc(sizeof *before);
    tod_orig_save_report r; uint8_t b[1024]={0}; uint8_t *save=NULL; size_t p=0,n=0; uint64_t digest;
    static const uint32_t hero[]={10,300,50,90,80,70,60};
    CHECK(g && loaded && before);
    tod_game_init_synthetic(g,101,640,480); tod_game_init_synthetic(loaded,102,640,480);
    static const char level[] = "DrkCitadel_06Shrine";
    static const uint32_t world[] = {77, 12, 9, 8, 4, 2};
    p = tlv_begin(b);
    p = tlv_rec(b, p, TOD_ORIG_BIN_LEVEL, sizeof level - 1);
    memcpy(b + p, level, sizeof level - 1);
    p += sizeof level - 1;
    p = tlv_rec(b, p, TOD_ORIG_BIN_CLAN, 4);
    memcpy(b + p, "Mori", 4);
    p += 4;
    size_t gold_pos = p;
    p = put32(b, tlv_rec(b, p, TOD_ORIG_BIN_GOLD, 4), 4321);
    size_t hero_pos = p;
    for (unsigned i = 0; i < 2; ++i) {
        p = tlv_rec(b, p, TOD_ORIG_BIN_HERO, 29);
        b[p++] = i ? 6 : 0;
        for (size_t k = 0; k < 7; ++k) p = put32(b, p, hero[k]);
    }
    for (uint32_t id = 0; id < 12; ++id) {
        p = tlv_rec(b, p, TOD_ORIG_BIN_QUEST, 16);
        p = put32(b, p, id);
        p = put32(b, p, id == 0 || id == 11 ? 2 : 0);
        p = put32(b, p, id == 0 ? 2 : id == 11 ? 1 : 0);
        p = put32(b, p, id == 0 ? 3 : id == 11 ? 1 : 0);
    }
    p = tlv_rec(b, p, TOD_ORIG_BIN_CAMPAIGN, 12);
    p = put32(b, p, 1);
    p = put32(b, p, 1);
    p = put32(b, p, 3);
    p = tlv_rec(b, p, TOD_ORIG_BIN_WORLD, 24);
    for (size_t i = 0; i < 6; ++i) p = put32(b, p, world[i]);
    p = tlv_rec(b, p, TOD_ORIG_BIN_DOORS, 64);
    p = put64(b, p, UINT64_C(0x123456789abcdef0));
    for (int i = 1; i < 7; ++i) p = put64(b, p, 0);
    p = put64(b, p, UINT64_C(0x8000000000000001));
    tlv_finish(b, p);
    CHECK(tod_orig_save_import_buf(b,p,g,&r));
    CHECK(r.status==TOD_ORIG_SAVE_OK && r.is_binary && r.gold_imported && r.world_imported && r.quests_imported==12);
    CHECK(r.heroes_imported == 2 && g->party[0].level == 10 && g->reserves[2].dex == 80);
    CHECK(r.unsupported_sections == TOD_ORIG_UNMAPPED_WORLD);
    CHECK(r.gold==4321 && !strcmp(r.clan_name,"Mori") && !strcmp(r.level_name,"DrkCitadel_06Shrine"));
    CHECK(!g->has_vfs && !strcmp(g->level_name, "SyntheticField"));
    CHECK(g->emlt_opened[0] == 0 && g->emlt_opened[7] == 0);
    CHECK(g->gold==4321 && !strcmp(g->clan_name,"Mori") && g->quests.status[0]==TOD_QSTAT_DONE && g->quests.status[11]==TOD_QSTAT_DONE);
    CHECK(g->quests.campaign_victory && g->quests.ng_plus_unlocked && g->quests.ng_plus_cycle==3);
    CHECK(g->kills==77 && g->transitions==12 && g->health_potions==9 && g->ki_potions==8 && g->antidote_potions==4 && g->restorative_potions==2);
    snprintf(g->level_name, sizeof g->level_name, "%s", "DrkCitadel_06Shrine");
    CHECK(tod_orig_save_import_buf(b,p,g,&r));
    CHECK(!r.unsupported_sections);
    CHECK(g->emlt_opened[0]==UINT64_C(0x123456789abcdef0) && g->emlt_opened[7]==UINT64_C(0x8000000000000001));
    digest=tod_game_digest(g); CHECK(tod_game_save_encode(g,&save,&n)==0 && tod_game_save_decode(loaded,save,n)==0);
    CHECK(tod_game_digest(loaded)==digest && loaded->gold==4321 && !strcmp(loaded->clan_name,"Mori"));
    CHECK(!strcmp(g->level_name, "DrkCitadel_06Shrine") && !strcmp(loaded->level_name, "DrkCitadel_06Shrine"));
    CHECK(!strcmp(r.level_name, "DrkCitadel_06Shrine"));
    CHECK(loaded->quests.status[0]==TOD_QSTAT_DONE && loaded->quests.status[11]==TOD_QSTAT_DONE && loaded->quests.campaign_victory && loaded->quests.ng_plus_unlocked && loaded->quests.ng_plus_cycle==3);
    CHECK(loaded->kills==77 && loaded->transitions==12 && loaded->health_potions==9 && loaded->ki_potions==8 && loaded->antidote_potions==4 && loaded->restorative_potions==2);
    CHECK(loaded->emlt_opened[0]==UINT64_C(0x123456789abcdef0) && loaded->emlt_opened[7]==UINT64_C(0x8000000000000001));
    /* Each failure is checked against the complete game object snapshot. */
    memcpy(before,g,sizeof *g);
    b[12] ^= 1;
    CHECK(rejected(b, p, g, before, TOD_ORIG_SAVE_ERR_SYNTAX, 12));
    b[12] ^= 1;
    b[0] = 'X';
    CHECK(rejected(b, p, g, before, TOD_ORIG_SAVE_ERR_MISSING_REQUIRED, p));
    b[0] = 'T';
    CHECK(rejected(b, 20, g, before, TOD_ORIG_SAVE_ERR_TRUNCATED, 8));
    CHECK(rejected(b, p - 1, g, before, TOD_ORIG_SAVE_ERR_TRUNCATED, 8));
    b[p] = 0xff;
    CHECK(rejected(b, p + 1, g, before, TOD_ORIG_SAVE_ERR_SYNTAX, p));
    tlv_finish(b, p + 1);
    CHECK(rejected(b, p + 1, g, before, TOD_ORIG_SAVE_ERR_TRUNCATED, p));
    size_t end = tlv_rec(b, p, 0xff, 0);
    tlv_finish(b, end);
    CHECK(rejected(b, end, g, before, TOD_ORIG_SAVE_ERR_SYNTAX, p));
    end = put32(b, tlv_rec(b, p, TOD_ORIG_BIN_GOLD, 4), 1);
    tlv_finish(b, end - 1);
    CHECK(rejected(b, end - 1, g, before, TOD_ORIG_SAVE_ERR_TRUNCATED, p));
    tlv_finish(b, end);
    CHECK(rejected(b, end, g, before, TOD_ORIG_SAVE_ERR_DUPLICATE, p));
    end = tlv_rec(b, p, TOD_ORIG_BIN_LEVEL, 4);
    memcpy(b + end, "Cave", 4);
    tlv_finish(b, end + 4);
    CHECK(rejected(b, end + 4, g, before, TOD_ORIG_SAVE_ERR_CONFLICT, p));
    put32(b, gold_pos + 3, 10000001);
    tlv_finish(b, p);
    CHECK(rejected(b, p, g, before, TOD_ORIG_SAVE_ERR_RANGE, gold_pos));
    put32(b, gold_pos + 3, 4321);
    tlv_finish(b, hero_pos);
    CHECK(rejected(b, hero_pos, g, before, TOD_ORIG_SAVE_ERR_MISSING_REQUIRED, hero_pos));

    memset(b, 0, sizeof b); p = tag(b, 0, "Citadel1_Shrine");
    p = record(b, p, "Leader", hero) - 1;
    CHECK(!tod_orig_save_import_buf(b,p,g,&r) && r.status==TOD_ORIG_SAVE_ERR_TRUNCATED && !memcmp(before,g,sizeof *g));
    p = tag(b, 0, "Citadel1_Shrine");
    while (p < 32) b[p++] = 0xff;
    CHECK(!tod_orig_save_import_buf(b, p, g, &r) && r.status == TOD_ORIG_SAVE_ERR_MISSING_REQUIRED && r.error_offset == p);
    static const char dup[]="[Clan]\nClanName=Mori\nLevel=Citadel1_Shrine\nGold=2\nGold=3\n[Hero.Leader]\nLevel=1\nHP=1\nKi=0\nSTR=1\nDEX=1\nVIT=1\nCHA=0\n";
    CHECK(!tod_orig_save_import_buf((const uint8_t*)dup,sizeof dup-1,g,&r) && r.status==TOD_ORIG_SAVE_ERR_DUPLICATE && !memcmp(before,g,sizeof *g));
    static const char range[]="[Clan]\nClanName=Mori\nLevel=Citadel1_Shrine\nGold=10000001\n[Hero.Leader]\nLevel=1\nHP=1\nKi=0\nSTR=1\nDEX=1\nVIT=1\nCHA=0\n";
    CHECK(!tod_orig_save_import_buf((const uint8_t*)range,sizeof range-1,g,&r) && r.status==TOD_ORIG_SAVE_ERR_RANGE && !memcmp(before,g,sizeof *g));
    static const char empty_hero[] = "[Clan]\nClanName=Mori\nLevel=Citadel1_Shrine\nGold=2\n"
        "[Hero.Leader]\nLevel=1\nHP=1\nKi=0\nSTR=1\nDEX=1\nVIT=1\nCHA=0\n[Hero.Wizard]\n";
    CHECK(!tod_orig_save_import_buf((const uint8_t *)empty_hero, sizeof empty_hero - 1, g, &r) && r.status == TOD_ORIG_SAVE_ERR_MISSING_REQUIRED && !memcmp(before, g, sizeof *g));
    static const char bad_status[] =
        "[Clan]\nClanName=Mori\nLevel=Citadel1_Shrine\nGold=2\n"
        "[Hero.Leader]\nLevel=1\nHP=1\nKi=0\nSTR=1\nDEX=1\nVIT=1\nCHA=0\n"
        "[Quests]\nSQ01=9\n";
    CHECK(!tod_orig_save_import_buf((const uint8_t *)bad_status, sizeof bad_status - 1, g, &r));
    CHECK(r.status == TOD_ORIG_SAVE_ERR_RANGE);
    CHECK(!memcmp(before, g, sizeof *g));
    static const char qconf[]="[Clan]\nClanName=Mori\nLevel=Citadel1_Shrine\nGold=2\n[Hero.Leader]\nLevel=1\nHP=1\nKi=0\nSTR=1\nDEX=1\nVIT=1\nCHA=0\n[Quests]\nSQ12=2,1,1\nCampaignVictory=0\n";
    CHECK(!tod_orig_save_import_buf((const uint8_t*)qconf,sizeof qconf-1,g,&r) && r.status==TOD_ORIG_SAVE_ERR_CONFLICT && r.error_offset>0 && !memcmp(before,g,sizeof *g));
    static const char fulltext[] =
        "[Clan]\nClanName=Mori\nLevel=Citadel1_Shrine\nGold=10\n"
        "[Hero.Leader]\nLevel=1\nHP=1\nKi=0\nSTR=1\nDEX=1\nVIT=1\nCHA=0\n"
        "[Quests]\nSQ01=2,2,3\nSQ02=0,0,0\nSQ03=0,0,0\nSQ04=0,0,0\n"
        "SQ05=0,0,0\nSQ06=0,0,0\nSQ07=0,0,0\nSQ08=0,0,0\n"
        "SQ09=0,0,0\nSQ10=0,0,0\nSQ11=0,0,0\nSQ12=2,1,1\n"
        "CampaignVictory=1\nNGPlusUnlocked=1\nNGPlusCycle=1\n"
        "[World]\nKills=15\nTransitions=2\nHealthPotions=6\nKiPotions=3\nAntidotePotions=1\nRestorativePotions=2\n"
        "OpenedMask0=0x55\nOpenedMask1=0\nOpenedMask2=0\nOpenedMask3=0\n"
        "OpenedMask4=0\nOpenedMask5=0\nOpenedMask6=0\nOpenedMask7=0\n";
    snprintf(g->level_name, sizeof g->level_name, "%s", "Citadel1_Shrine");
    CHECK(tod_orig_save_import_buf((const uint8_t*)fulltext,sizeof fulltext-1,g,&r) && !r.unsupported_sections && g->quests.campaign_victory && g->quests.ng_plus_unlocked && g->quests.ng_plus_cycle==1 && g->kills==15 && g->emlt_opened[0]==0x55);
    CHECK(r.quests_imported == 12 && r.world_imported && g->emlt_opened[7] == 0);
    /* Keep all other fields present so only SQ01 makes the section partial. */
    char partial[sizeof fulltext];
    memcpy(partial, fulltext, sizeof partial);
    char *sq01 = strstr(partial, "SQ01=2,2,3");
    CHECK(sq01);
    sq01[5] = '1';
    memmove(sq01 + 6, sq01 + 10, strlen(sq01 + 10) + 1);
    CHECK(tod_orig_save_import_buf((const uint8_t *)partial, strlen(partial), g, &r));
    CHECK(g->quests.status[0] == TOD_QSTAT_ACTIVE && g->quests.progress[0] == 0 && g->quests.obj_mask[0] == 0);
    CHECK(r.quests_imported == 12 && r.unsupported_sections == TOD_ORIG_UNMAPPED_QUESTS);

    g->quests.progress[0] = 1;
    g->quests.obj_mask[0] = 1;
    CHECK(tod_orig_save_import_buf((const uint8_t *)partial, strlen(partial), g, &r));
    CHECK(g->quests.status[0] == TOD_QSTAT_ACTIVE && g->quests.progress[0] == 1 && g->quests.obj_mask[0] == 1);

    sq01[5] = '0';
    CHECK(tod_orig_save_import_buf((const uint8_t *)partial, strlen(partial), g, &r));
    CHECK(g->quests.status[0] == TOD_QSTAT_AVAILABLE && g->quests.progress[0] == 0 && g->quests.obj_mask[0] == 0);

    static const char text_tail[] =
        "; note\rmore\n"
        "[Hero.Leader]\nLevel=1\nHP=1\nKi=0\nSTR=1\nDEX=1\nVIT=1\nCHA=0\n"
        "[Clan]\nLevel=Citadel1_Shrine\nGold=2\nClanName=TailValue";
    CHECK(tod_orig_save_import_buf((const uint8_t *)text_tail, sizeof text_tail - 1, g, &r));
    CHECK(!r.is_binary && !strcmp(g->clan_name, "TailValue"));
cleanup:
    free(save); free(before); if(g)tod_game_shutdown(g); if(loaded)tod_game_shutdown(loaded); free(g); free(loaded); return result;
}
int main(void)
{
    static const char text[] = "[Clan]\nClanName=Moon\nLevel=Citadel1_Shrine\nGold=1234\n"
        "[Hero.Leader]\nLevel=12\nHP=321\nKi=50\nSTR=100\nDEX=80\nVIT=90\nCHA=60\n"
        "[Hero.Ninja]\nLevel=7\nHP=0\nKi=40\nSTR=30\nDEX=40\nVIT=50\nCHA=25\n";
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
    CHECK(g->party[0].alive && g->reserves[2].hp == 0 && !g->reserves[2].alive);
    CHECK(g->party[0].str == 100 && g->reserves[2].level == 7 && g->reserves[2].dex == 40);
    CHECK(!strcmp(report.clan_name, "Moon") && !strcmp(g->clan_name, "Moon") && !strcmp(report.level_name, "Citadel1_Shrine"));
    CHECK(report.gold == 1234 && report.heroes_imported == 2 && report.unsupported_sections);
    CHECK(tod_game_save_encode(g, &native, &len) == 0);
    CHECK(tod_game_save_decode(loaded, native, len) == 0);
    CHECK(loaded->party[0].alive && loaded->reserves[2].hp == 0 && !loaded->reserves[2].alive);
    CHECK(loaded->gold == 1234 && !strcmp(g->clan_name, "Moon") && !strcmp(loaded->clan_name, "Moon") && loaded->party[0].level == 12 && loaded->reserves[2].dex == 40);
    memcpy(before, g, sizeof *g);
    CHECK(!tod_orig_save_import_buf((const uint8_t *)"TODS0001", 8, g, &report));
    CHECK(report.status == TOD_ORIG_SAVE_ERR_NATIVE_FORMAT && !memcmp(before, g, sizeof *g));
    CHECK(!tod_orig_save_import_buf(native, len, g, &report));
    CHECK(strstr(report.summary, "TODS") && !memcmp(before, g, sizeof *g));
    CHECK(!tod_orig_save_import_buf(NULL, 0, g, &report) && !memcmp(before, g, sizeof *g));
    memset(garbage, 0xa5, sizeof garbage);
    CHECK(!tod_orig_save_import_buf(garbage, sizeof garbage, g, &report) && !memcmp(before, g, sizeof *g));
    CHECK(!tod_orig_save_import_buf(garbage, TOD_ORIG_SAVE_MAX_BYTES + 1u, g, &report) && !memcmp(before, g, sizeof *g));
    pos = 0;
    binary[pos++] = 0xff;
    pos = tag(binary, pos, "Citadel1_Shrine");
    pos = tag(binary, pos, "Gold");
    pos = put32(binary, pos, UINT32_MAX);
    pos = record(binary, pos, "Leader", leader);
    CHECK(tod_orig_save_import_buf(binary, pos, g, &report));
    CHECK(!report.gold_imported && report.heroes_imported == 1 && g->gold == before->gold);
    pos = tag(binary, pos, "MyGold");
    pos = put32(binary, pos, 100);
    CHECK(tod_orig_save_import_buf(binary, pos, g, &report) && !report.gold_imported && g->gold == before->gold);
    pos = 0;
    pos = tag(binary, pos, "Citadel1_Shrine");
    binary[pos++] = 0xff;
    size_t leader_offset = pos;
    pos = record(binary, pos, "Leader", leader);
    binary[pos++] = 0xfe;
    pos = record(binary, pos, "Wizard", wizard);
    /* Retain opaque data between records and verify legacy campaign state stays intact. */
    CHECK(tod_orig_save_import_buf(binary, pos, g, &report));
    g->quests.campaign_victory = false;
    g->quests.ng_plus_unlocked = true;
    g->quests.ng_plus_cycle = 2;
    static const char cycle_only[] =
        "[Clan]\nClanName=Moon\nLevel=Citadel1_Shrine\nGold=1234\n"
        "[Hero.Leader]\nLevel=1\nHP=1\nKi=0\nSTR=1\nDEX=1\nVIT=1\nCHA=0\n"
        "[Quests]\nNGPlusCycle=1\n";
    memcpy(before, g, sizeof *g);
    CHECK(!tod_orig_save_import_buf((const uint8_t *)cycle_only, sizeof cycle_only - 1, g, &report));
    CHECK(report.status == TOD_ORIG_SAVE_ERR_CONFLICT && report.error_offset == 14 && !memcmp(before, g, sizeof *g));
    CHECK(tod_orig_save_import_buf(binary, pos, g, &report) && report.is_binary);
    CHECK(!g->quests.campaign_victory && g->quests.ng_plus_unlocked && g->quests.ng_plus_cycle == 2);
    CHECK(!report.gold_imported && g->gold == 1234);
    CHECK(g->party[0].level == 10 && g->party[3].level == 8 && g->party[3].ki == 80);
    CHECK(report.heroes_imported == 2 && !strcmp(report.level_name, "Citadel1_Shrine"));
    CHECK(!strcmp(g->level_name, "SyntheticField"));
    CHECK(report.unsupported_sections == (TOD_ORIG_UNMAPPED_CLAN | TOD_ORIG_UNMAPPED_GOLD |
                                          TOD_ORIG_UNMAPPED_QUESTS | TOD_ORIG_UNMAPPED_WORLD));
    memcpy(before, g, sizeof *g);
    binary[leader_offset + sizeof "Leader"] = 0;
    CHECK(!tod_orig_save_import_buf(binary, pos, g, &report) && !memcmp(before, g, sizeof *g));
    CHECK(report.status == TOD_ORIG_SAVE_ERR_RANGE && report.error_offset == leader_offset);

    pos = 0;
    const char *names[] = {"Citadel1_Shrine", "Leader", "Wizard"};
    for (size_t i = 0; i < 3; ++i) {
        for (size_t k = 0; k <= strlen(names[i]); ++k) {
            binary[pos++] = (uint8_t)names[i][k];
            binary[pos++] = 0;
        }
        if (i) {
            const uint32_t *values = i == 1 ? leader : wizard;
            for (size_t k = 0; k < 7; ++k) pos = put32(binary, pos, values[k]);
        }
        binary[pos++] = 0xff;
    }
    CHECK(tod_orig_save_import_buf(binary, pos, g, &report) && report.heroes_imported == 2);
    CHECK(!strcmp(report.level_name, "Citadel1_Shrine") && g->party[3].ki == 80);
    CHECK(!g->quests.campaign_victory && g->quests.ng_plus_unlocked && g->quests.ng_plus_cycle == 2);
cleanup:
    free(native); free(before);
    if (g) tod_game_shutdown(g);
    if (loaded) tod_game_shutdown(loaded);
    free(g); free(loaded);
    if (!result && test_complete_imports() != 0) result = 1;
    return result;
}
