#include "sim/quests.h"
#include "sim/game.h"
#include "fmt/seq.h"
#include <ctype.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const tod_quest_def defs[TOD_QUEST_COUNT] = {
    {"SQ01", "Reclaim the Citadel", "Defeat Shadow Commander & Sorcerer in Citadel", "Citadel", 2, 150, 120, "SQ01_2_Daimyo", false},
    {"SQ02", "Find Blacksmith & Priest", "Speak with the Blacksmith and Priest", "Outside", 2, 150, 100, "SQ02_1_Daimyo", false},
    {"SQ03", "Stop the Soul Grinder", "Defeat Fatboy & free captive villagers", "Village", 2, 200, 150, "SQ03_1_Villager", false},
    {"SQ04", "Aid Rival Daimyo", "Clear enemy forces in neighboring castles", "Castle", 4, 250, 180, "SQ04_1a_Daimyo", true},
    {"SQ05", "Liberate the Second Pen", "Defeat Grinder/Warden and free Captives", "Wilder", 2, 250, 200, "SQ05_1_Villager", false},
    {"SQ06", "Cleanse the Wilderness", "Purge demon patrols across the Wilderness", "Wild", 6, 300, 240, "SQ06", true},
    {"SQ07", "Reclaim Shrine Relics", "Clear the corrupted caves and crypts", "Cave", 5, 350, 260, "SQ07", true},
    {"SQ08", "Evil Monk & Ghost Armor", "Vanquish the Evil Monk & BakeYoroi", "Crypt", 2, 400, 300, "SQ08", false},
    {"SQ09", "Assault Inner Fortress", "Clear enemies in the Inner Fortress", "Fort", 5, 450, 350, "SQ09", true},
    {"SQ10", "Breach the Dark Gate", "Clear enemies at the Dark Gate", "Dark", 5, 500, 400, "SQ10", true},
    {"SQ11", "Defeat Throne Guard", "Slay Zanshin's Elite Guard", "Throne", 4, 600, 450, "SQ11_2_Daimyo", false},
    {"SQ12", "Slay the Dark Warlord", "Confront and defeat Zanshin", "Throne", 1, 1000, 800, "SQ12", false}
};
const tod_quest_def *tod_quest_get_def(size_t index)
{
    return index < TOD_QUEST_COUNT ? &defs[index] : NULL;
}
void tod_quests_init(tod_quest_state *q)
{
    if (!q) return;
    memset(q, 0, sizeof *q);
    q->status[0] = TOD_QSTAT_AVAILABLE;
}
void tod_quests_show_dialogue(tod_quest_state *q, const char *speaker, const char *text, const char *voice, uint32_t ttl)
{
    if (!q) return;
    if (q->dlg_active) {
        if (q->dlg_qcount < 4) {
            tod_dlg_entry *entry = &q->dlg_queue[q->dlg_qcount++];
            (void)snprintf(entry->speaker, sizeof entry->speaker, "%s", speaker ? speaker : "");
            (void)snprintf(entry->text, sizeof entry->text, "%s", text ? text : "");
            (void)snprintf(entry->voice_path, sizeof entry->voice_path, "%s", voice ? voice : "");
            entry->ttl = ttl;
        }
        return;
    }
    (void)snprintf(q->dlg_speaker, sizeof q->dlg_speaker, "%s", speaker ? speaker : "");
    (void)snprintf(q->dlg_text, sizeof q->dlg_text, "%s", text ? text : "");
    (void)snprintf(q->voice_path, sizeof q->voice_path, "%s", voice ? voice : "");
    q->voice_pending = q->voice_path[0] != '\0';
    q->dlg_active = true;
    q->dlg_ttl = ttl;
}
void tod_quests_dismiss_dialogue(tod_quest_state *q)
{
    if (!q) return;
    if (q->dlg_qcount) {
        tod_dlg_entry entry = q->dlg_queue[0];
        --q->dlg_qcount;
        memmove(&q->dlg_queue[0], &q->dlg_queue[1], q->dlg_qcount * sizeof q->dlg_queue[0]);
        q->dlg_active = false;
        tod_quests_show_dialogue(q, entry.speaker, entry.text, entry.voice_path, entry.ttl);
    } else {
        q->dlg_active = false; q->dlg_ttl = 0; q->voice_pending = false;
    }
}
void tod_quests_tick(tod_quest_state *q)
{
    if (q && q->dlg_active && q->dlg_ttl && --q->dlg_ttl == 0)
        tod_quests_dismiss_dialogue(q);
}
static bool contains(const char *s, const char *needle)
{
    if (!s || !needle || !*needle) return false;
    for (; *s; ++s) {
        const char *a = s, *b = needle;
        while (*a && *b && tolower((unsigned char)*a) == tolower((unsigned char)*b)) { ++a; ++b; }
        if (!*b) return true;
    }
    return false;
}
static bool ci_eq(const char *a, const char *b)
{
    if (!a || !b) return false;
    while (*a && *b && tolower((unsigned char)*a) == tolower((unsigned char)*b)) { ++a; ++b; }
    return *a == '\0' && *b == '\0';
}
static bool quest_matches_area(size_t i, const char *level)
{
    if (i == 10)
        return (contains(level, defs[10].target_area) && !contains(level, "Citadel")) ||
               ci_eq(level, "DrkCitadel_05Lair") || ci_eq(level, "DrkCitadel_06Shrine");
    if (i == 11)
        return (contains(level, defs[11].target_area) && !contains(level, "Citadel")) ||
               ci_eq(level, "DrkCitadel_06Shrine") || ci_eq(level, "Cave_DrkWarlord");
    return contains(level, defs[i].target_area) || (i == 6 && contains(level, "Crypt"));
}
static bool tod_seq_load_vfs(const tod_vfs *vfs, const char *path, tod_seq_table *table)
{
    uint8_t *buf = NULL;
    size_t len = 0;
    if (tod_vfs_read_all(vfs, path, 1024 * 1024, &buf, &len) != TOD_VFS_OK) return false;
    bool ok = tod_seq_parse(buf, len, table);
    free(buf);
    return ok;
}
void tod_quests_personal_summary(const tod_vfs *vfs, const char *hero_id, char *out, size_t out_cap)
{
    static const char *const classes[] = {"Leader", "Swordsman", "Archer", "Wizard", "Berserker", "Brick", "Ninja"};
    static const char *const fallback[] = {
        "Lead the clan against the Dark Warlord", "Defend the clan with your sword",
        "Protect the clan with your bow", "Aid the clan with your magic",
        "Fight the demons threatening the clan", "Guard the clan against its enemies",
        "Strike against the clan's enemies"
    };
    static const tod_vfs *cached_vfs;
    static char summaries[7][200];
    static bool attempted;
    if (!out || !out_cap) return;
    out[0] = '\0';
    size_t cls = 0;
    while (cls < 7 && !ci_eq(hero_id, classes[cls])) ++cls;
    if (cls == 7) return;
    if (vfs && (!attempted || cached_vfs != vfs)) {
        tod_seq_table table;
        memset(summaries, 0, sizeof summaries);
        cached_vfs = vfs;
        attempted = true;
        if (tod_seq_load_vfs(vfs, "Quests/PersonalQuests.seq", &table)) {
            for (size_t i = 0; i < 7; ++i) {
                const tod_seq_line *line = tod_seq_find(&table, classes[i]);
                if (line) snprintf(summaries[i], sizeof summaries[i], "%s", line->text);
            }
        }
    }
    const char *s = vfs && cached_vfs == vfs && summaries[cls][0] ? summaries[cls] : fallback[cls];
    size_t n = 0;
    while (*s && n + 1 < out_cap) {
        unsigned char c = (unsigned char)*s++;
        if (isspace(c)) { if (n && out[n - 1] != ' ') out[n++] = ' '; }
        else if (!iscntrl(c)) out[n++] = (char)c;
    }
    if (n && out[n - 1] == ' ') --n;
    out[n] = '\0';
}
static bool show_script(tod_game *g, const char *key, const char *speaker)
{
    uint8_t *buf = NULL;
    size_t len = 0;
    tod_seq_table table;
    bool shown = false;
    if (!key || !*key || !g->has_vfs || !g->vfs) return false;
    if (tod_vfs_read_all(g->vfs, "Quests/DialogScript.seq", 1024 * 1024, &buf, &len) != TOD_VFS_OK) return false;
    if (tod_seq_parse(buf, len, &table)) {
        const tod_seq_line *line = tod_seq_find(&table, key);
        if (line) { tod_quests_show_dialogue(&g->quests, speaker, line->text, line->wav_path, 300); shown = true; }
    }
    free(buf);
    return shown;
}
static void activate(tod_game *g, size_t i, bool announce_intro)
{
    if (g->quests.status[i] != TOD_QSTAT_AVAILABLE) return;
    g->quests.status[i] = TOD_QSTAT_ACTIVE;
    if (!announce_intro) {
        char msg[96];
        (void)snprintf(msg, sizeof msg, "Quest started: %s", defs[i].title);
        tod_game_push_msg(g, msg);
    } else if (!show_script(g, defs[i].voice_hint, defs[i].title))
        tod_quests_show_dialogue(&g->quests, defs[i].title, defs[i].objective, NULL, 300);
}
static void advance(tod_game *g, size_t i, uint16_t objective, bool announce_intro)
{
    tod_quest_state *q = &g->quests;
    char msg[96];
    if (q->status[i] == TOD_QSTAT_DONE) return;
    activate(g, i, announce_intro);
    if (objective) {
        q->obj_mask[i] |= objective;
        q->progress[i] = (q->obj_mask[i] & 1u) + ((q->obj_mask[i] >> 1) & 1u);
    } else if (q->progress[i] < defs[i].goal) ++q->progress[i];
    if (q->progress[i] < defs[i].goal) return;
    q->status[i] = TOD_QSTAT_DONE;
    g->gold = g->gold > INT32_MAX - (int32_t)defs[i].reward_gold ? INT32_MAX : g->gold + (int32_t)defs[i].reward_gold;
    for (size_t j = 0; j < TOD_GAME_PARTY; ++j) {
        tod_game_hero *h = &g->party[j];
        if (h->alive) h->xp = h->xp > INT32_MAX - (int32_t)defs[i].reward_xp ? INT32_MAX : h->xp + (int32_t)defs[i].reward_xp;
    }
    if (g->audio_event_count < TOD_GAME_AUDIO_MAX) {
        tod_game_audio_ev *ev = &g->audio_events[g->audio_event_count++];
        *ev = (tod_game_audio_ev){.kind = TOD_AUD_EV_LEVEL_UP};
    }
    (void)snprintf(msg, sizeof msg, "Quest complete: %s", defs[i].title);
    tod_game_push_msg(g, msg);
    if (i == 0) activate(g, 1, announce_intro);
    if (i == 11) {
        q->campaign_victory = true;
        q->ng_plus_unlocked = true;
        tod_quests_show_dialogue(q, defs[i].title, "Zanshin is defeated. Victory!", NULL, 300);
    }
}
void tod_quests_on_level_enter(struct tod_game *g, const char *level)
{
    if (!g || !level || g->in_procedural_dungeon) return;
    for (size_t i = 0; i < TOD_QUEST_COUNT; ++i)
        if (quest_matches_area(i, level)) activate(g, i, true);
}
void tod_quests_on_kill_named(struct tod_game *g, const char *id, const char *name)
{
    if (!g || g->in_procedural_dungeon) return;
#define MATCH(s) (ci_eq(id, (s)) || ci_eq(name, (s)))
#define AREA(i) (!g->level_loaded || quest_matches_area((i), g->level_name))
    if (AREA(11) && (MATCH("DarkWarlord") || MATCH("Dark Warlord") || MATCH("Zanshin") || MATCH("MSQ12_DarkWarlord"))) advance(g, 11, 1u, true);
    else if (AREA(0) && (MATCH("ShadowCommander") || MATCH("Shadow Commander"))) advance(g, 0, 1u, true);
    else if (AREA(0) && MATCH("Sorcerer")) advance(g, 0, 2u, true);
    else if (AREA(0) && ((id && strncmp(id, "SQ01_", 5) == 0 && contains(id, "Sorcerer")) ||
                         (name && strncmp(name, "SQ01_", 5) == 0 && contains(name, "Sorcerer")))) advance(g, 0, 2u, true);
    else if (AREA(0) && ((id && strncmp(id, "SQ01_", 5) == 0 && (contains(id, "Commander") || contains(id, "General"))) ||
                         (name && strncmp(name, "SQ01_", 5) == 0 && (contains(name, "Commander") || contains(name, "General"))))) advance(g, 0, 1u, true);
    else if (AREA(7) && (MATCH("BakeYoroi_SQ08") || MATCH("BakeYoroi"))) advance(g, 7, 1u, true);
    else if (AREA(7) && (MATCH("EvilMonk") || MATCH("Evil Priest"))) advance(g, 7, 2u, true);
    else if (AREA(2) && (MATCH("Fatboy") || MATCH("Grinder"))) advance(g, 2, 1u, true);
    else if (AREA(4) && (MATCH("Grinder") || MATCH("Warden"))) advance(g, 4, 1u, true);
#undef AREA
#undef MATCH
    if (g->quests.status[10] == TOD_QSTAT_ACTIVE && quest_matches_area(10, g->level_name) &&
        (contains(id, "Guard") || contains(name, "Guard") || contains(id, "Elite") || contains(name, "Elite")))
        advance(g, 10, 0, true);
    for (size_t i = 0; i < TOD_QUEST_COUNT; ++i) {
        if (!defs[i].area_kill_quest || g->quests.status[i] != TOD_QSTAT_ACTIVE) continue;
        if (quest_matches_area(i, g->level_name)) { advance(g, i, 0, true); return; }
    }
}
void tod_quests_on_kill(struct tod_game *g, const char *id)
{
    tod_quests_on_kill_named(g, id, NULL);
}
void tod_quests_on_talk_npc_named(struct tod_game *g, const char *id, const char *name)
{
    const char *speaker = name && *name ? name : id;
    if (!g || !speaker || !*speaker || g->in_procedural_dungeon) return;
    if (contains(id, "Blacksmith") || contains(name, "Blacksmith"))
        advance(g, 1, 1u, false);
    else if (contains(id, "Priest") || contains(name, "Priest"))
        advance(g, 1, 2u, false);
    else if (contains(id, "Villager") || contains(name, "Villager") ||
             contains(id, "Captive") || contains(name, "Captive")) {
        if (g->quests.status[2] == TOD_QSTAT_ACTIVE && contains(g->level_name, defs[2].target_area))
            advance(g, 2, 2u, false);
        if (g->quests.status[4] == TOD_QSTAT_ACTIVE && contains(g->level_name, defs[4].target_area))
            advance(g, 4, 2u, false);
    }
    if (!show_script(g, id, speaker) && !show_script(g, name, speaker))
        tod_quests_show_dialogue(&g->quests, speaker, "Greetings, samurai.", NULL, 300);
}
void tod_quests_on_talk_npc(struct tod_game *g, const char *id)
{
    tod_quests_on_talk_npc_named(g, id, NULL);
}
