#ifndef TOD_SIM_QUESTS_H
#define TOD_SIM_QUESTS_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "vfs/vfs.h"

enum { TOD_QUEST_COUNT = 12 };
typedef enum { TOD_QSTAT_AVAILABLE = 0, TOD_QSTAT_ACTIVE = 1, TOD_QSTAT_DONE = 2 } tod_quest_status;
typedef struct {
    const char *code, *title, *objective, *target_area;
    uint32_t goal, reward_gold, reward_xp;
    const char *voice_hint;
    bool area_kill_quest;
} tod_quest_def;
typedef struct { char speaker[32]; char text[224]; char voice_path[128]; uint32_t ttl; } tod_dlg_entry;
typedef struct {
    tod_quest_status status[TOD_QUEST_COUNT];
    uint32_t progress[TOD_QUEST_COUNT];
    uint16_t obj_mask[TOD_QUEST_COUNT];
    bool campaign_victory, ng_plus_unlocked;
    uint32_t ng_plus_cycle;
    bool dlg_active;
    char dlg_speaker[32], dlg_text[224];
    uint32_t dlg_ttl;
    bool voice_pending;
    char voice_path[128];
    tod_dlg_entry dlg_queue[4];
    uint8_t dlg_qcount;
} tod_quest_state;
struct tod_game;
const tod_quest_def *tod_quest_get_def(size_t index);
void tod_quests_personal_summary(const tod_vfs *vfs, const char *hero_id, char *out, size_t out_cap);
void tod_quests_init(tod_quest_state *q);
void tod_quests_show_dialogue(tod_quest_state *q, const char *speaker, const char *text, const char *voice, uint32_t ttl);
void tod_quests_dismiss_dialogue(tod_quest_state *q);
void tod_quests_on_level_enter(struct tod_game *g, const char *level);
void tod_quests_on_kill_named(struct tod_game *g, const char *id, const char *name);
void tod_quests_on_talk_npc_named(struct tod_game *g, const char *id, const char *name);
void tod_quests_on_kill(struct tod_game *g, const char *id);
void tod_quests_on_talk_npc(struct tod_game *g, const char *id);
void tod_quests_tick(tod_quest_state *q);
#endif
