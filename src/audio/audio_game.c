/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "audio/audio_game.h"
#include "vfs/vfs_hash.h"

#include <stdio.h>
#include <string.h>
#include <ctype.h>

static const char button_click[] = "Interface/Sounds/ButtonClick.wav";

enum { CHARACTER_PATH_SLOTS = 128, SPELL_PATH_SLOTS = 32, PATH_CACHE_PROBES = 8 };

typedef struct character_path_entry {
    char actor_id[sizeof ((tod_game_audio_ev *)0)->actor_id];
    tod_game_audio_kind action;
    uint8_t armor_tier, weapon_slot;
    bool resolved;
    const char *path;
} character_path_entry;

typedef struct spell_path_entry {
    uint8_t spell_id;
    bool resolved;
    const char *path;
} spell_path_entry;

static const tod_vfs *cached_vfs;
static character_path_entry character_paths[CHARACTER_PATH_SLOTS];
static spell_path_entry spell_paths[SPELL_PATH_SLOTS];

void tod_audio_forget_game_paths(const tod_vfs *vfs)
{
    if (vfs != cached_vfs)
        return;
    memset(character_paths, 0, sizeof character_paths);
    memset(spell_paths, 0, sizeof spell_paths);
    cached_vfs = NULL;
}

const char *tod_audio_reverb_mode_name(int mode)
{
    static const char *const names[] = {"auto", "hall", "cavern", "outdoor", "sanctum", "off"};
    return names[mode >= 0 && mode < TOD_AUDIO_REVERB_MODE_COUNT ? mode : 0];
}

int tod_audio_reverb_mode_parse(const char *name)
{
    if (!name) return TOD_AUDIO_REVERB_MODE_AUTO;
    for (int i = 0; i < TOD_AUDIO_REVERB_MODE_COUNT; ++i) {
        const char *a = name, *b = tod_audio_reverb_mode_name(i);
        while (*a && *b && tolower((unsigned char)*a) == tolower((unsigned char)*b)) {
            ++a; ++b;
        }
        if (!*a && !*b) return i;
    }
    return TOD_AUDIO_REVERB_MODE_AUTO;
}

void tod_audio_apply_level_reverb(tod_audio_system *sys, const char *level_name, int mode)
{
    static const tod_audio_reverb_preset presets[] = {
        TOD_AUDIO_REVERB_OFF, TOD_AUDIO_REVERB_STONE_HALL, TOD_AUDIO_REVERB_CAVERN,
        TOD_AUDIO_REVERB_OUTDOOR, TOD_AUDIO_REVERB_DARK_SANCTUM, TOD_AUDIO_REVERB_OFF
    };
    tod_audio_reverb_preset preset = mode > TOD_AUDIO_REVERB_MODE_AUTO &&
        mode < TOD_AUDIO_REVERB_MODE_COUNT ? presets[mode] : tod_audio_reverb_for_level(level_name);
    tod_audio_set_reverb(sys, preset);
}

static bool path_starts(const char *path, const char *prefix)
{
    for (; *prefix; ++prefix, ++path)
        if (!*path || tod_vfs_normalize_path_byte((unsigned char)*path) !=
            tod_vfs_normalize_path_byte((unsigned char)*prefix))
            return false;
    return true;
}

static bool play_sound(tod_audio_system *sys, const char *path, uint8_t gain, int8_t pan)
{
    return tod_audio_play_vfs(sys, path, gain, pan) >= 0;
}

void tod_audio_play_ui_click(tod_audio_system *sys, bool select)
{
    if (sys && sys->vfs)
        (void)play_sound(sys, select ? "Interface/Sounds/MenuItemSelect.WAV" : button_click, 100, 0);
}

void tod_audio_play_level_music(tod_audio_system *sys, const tod_world_ini *ini,
                                const char *level_name)
{
    if (!sys || !sys->vfs)
        return;
    const tod_world_level_info *level = tod_world_ini_find(ini, level_name);
    if (level && level->music_path && *level->music_path) {
        char path[sizeof sys->music_path] = "Music/";
        char *ref = path + sizeof "Music/" - 1;
        size_t len = strlen(level->music_path);
        if (len < sizeof path - (sizeof "Music/" - 1)) {
            for (size_t i = 0; i <= len; ++i) {
                char ch = level->music_path[i];
                ref[i] = ch == '\\' ? '/' : ch;
            }
            if (tod_audio_play_music_vfs(sys, ref) == 0 ||
                tod_audio_play_music_vfs(sys, path) == 0)
                return;
        }
    }

    bool cave = false;
    for (const char *p = level_name; p && *p; ++p) {
        if (path_starts(p, "Cave") || path_starts(p, "Crypt")) {
            cave = true;
            break;
        }
    }
    (void)tod_audio_play_music_vfs(sys, cave ? "Music/CAVE1.mp3" : "Music/Castle.mp3");
}

static const char *find_character_wav(tod_audio_system *sys, const char *dir, const char *anim,
                                      const tod_game_audio_ev *ev, uint8_t gain, int8_t pan,
                                      bool *any_candidate_existed, bool *prior_existing_failed)
{
    char root[sizeof "Characters//" + TOD_CHAR_ANIM_DIR_MAX];
    snprintf(root, sizeof root, "Characters/%s/", dir);
    char folders[7][sizeof "Armor255/Weapon255//" + TOD_CHAR_ANIM_DIR_MAX];
    snprintf(folders[0], sizeof folders[0], "Armor%u/Weapon%u/%s/",
             ev->armor_tier, ev->weapon_slot, anim);
    snprintf(folders[1], sizeof folders[1], "Armor0/Weapon%u/%s/", ev->weapon_slot, anim);
    snprintf(folders[2], sizeof folders[2], "Armor%u/Weapon0/%s/", ev->armor_tier, anim);
    snprintf(folders[3], sizeof folders[3], "Armor0/Weapon0/%s/", anim);
    snprintf(folders[4], sizeof folders[4], "Weapon%u/%s/", ev->weapon_slot, anim);
    snprintf(folders[5], sizeof folders[5], "Weapon0/%s/", anim);
    snprintf(folders[6], sizeof folders[6], "%s/", anim);

    size_t root_len = strlen(root);
    size_t count = tod_vfs_count(sys->vfs);
    for (size_t rank = 0; rank < sizeof folders / sizeof folders[0]; ++rank) {
      for (size_t i = 0; i < count; ++i) {
        tod_vfs_stat stat;
        if (!tod_vfs_entry_at(sys->vfs, i, &stat) || !path_starts(stat.path, root))
            continue;
        const char *relative = stat.path + root_len;
        size_t len = strlen(relative);
        if (len <= 4 || !path_starts(relative + len - 4, ".wav"))
            continue;
        if (path_starts(relative, folders[rank])) {
            tod_vfs_stat st;
            if (!tod_vfs_stat_path(sys->vfs, stat.path, &st))
                continue;
            *any_candidate_existed = true;
            if (tod_audio_play_vfs(sys, st.path, gain, pan) >= 0)
                return st.path;
            *prior_existing_failed = true;
        }
      }
    }
    return NULL;
}

static const char *find_character_candidate(tod_audio_system *sys, const char *path,
                                            uint8_t gain, int8_t pan,
                                            bool *any_candidate_existed, bool *prior_existing_failed)
{
    tod_vfs_stat stat;
    if (tod_vfs_stat_path(sys->vfs, path, &stat)) {
        *any_candidate_existed = true;
        if (tod_audio_play_vfs(sys, stat.path, gain, pan) >= 0)
            return stat.path;
        *prior_existing_failed = true;
    }
    return NULL;
}

static const char *resolve_character_sound(tod_audio_system *sys, const tod_game_audio_ev *ev,
                                           const char *action, uint8_t gain, int8_t pan,
                                           bool *any_candidate_existed, bool *prior_existing_failed)
{
    const char *wav;
    char path[256];
    snprintf(path, sizeof path, "Config/Characters/%s.xml.bin", ev->actor_id);
    tod_char_anim_spec spec;
    const tod_char_anim_slot *slot = NULL;
    const char *dir = ev->actor_id;
    if (tod_char_anim_load_vfs(sys->vfs, path, &spec) == TOD_S8_ANIM_OK) {
        slot = tod_char_anim_find_slot(&spec, action);
        dir = spec.directory;
    }
    if (slot && slot->sound[0]) {
        if ((wav = find_character_candidate(sys, slot->sound, gain, pan, any_candidate_existed, prior_existing_failed)))
            return wav;
        snprintf(path, sizeof path, "Characters/%s/%s", dir, slot->sound);
        if ((wav = find_character_candidate(sys, path, gain, pan, any_candidate_existed, prior_existing_failed)))
            return wav;
    }
    snprintf(path, sizeof path, "Characters/%s/Sounds/%s.wav", dir, action);
    if ((wav = find_character_candidate(sys, path, gain, pan, any_candidate_existed, prior_existing_failed)))
        return wav;
    snprintf(path, sizeof path, "Characters/%s/%s.wav", dir, action);
    if ((wav = find_character_candidate(sys, path, gain, pan, any_candidate_existed, prior_existing_failed)))
        return wav;

    char default_anim[TOD_CHAR_ANIM_DIR_MAX];
    snprintf(default_anim, sizeof default_anim, "ANIM_%s", action);
    return find_character_wav(sys, dir, slot ? slot->anim_dir : default_anim, ev, gain, pan,
                              any_candidate_existed, prior_existing_failed);
}

static void play_character_sound(tod_audio_system *sys, const tod_game_audio_ev *ev,
                                 const char *action, uint8_t gain, int8_t pan)
{
    if (!ev->actor_id[0])
        return;
    uint32_t hash = UINT32_C(2166136261) ^ ((uint32_t)ev->kind << 16 |
        (uint32_t)ev->armor_tier << 8 | ev->weapon_slot);
    for (const char *id = ev->actor_id; *id; ++id)
        hash = (hash ^ (unsigned char)*id) * UINT32_C(16777619);
    size_t home = hash % CHARACTER_PATH_SLOTS;
    character_path_entry *entry = &character_paths[home];
    /* Bound probes so a full table still has constant lookup cost. */
    for (size_t i = 0; i < PATH_CACHE_PROBES; ++i) {
        character_path_entry *candidate = &character_paths[(home + i) % CHARACTER_PATH_SLOTS];
        if (!candidate->resolved) {
            entry = candidate;
            break;
        }
        if (candidate->action == ev->kind && candidate->armor_tier == ev->armor_tier &&
            candidate->weapon_slot == ev->weapon_slot && !strcmp(candidate->actor_id, ev->actor_id)) {
            if (candidate->path)
                (void)play_sound(sys, candidate->path, gain, pan);
            return;
        }
    }

    bool any_candidate_existed = false, prior_existing_failed = false;
    const char *wav = resolve_character_sound(sys, ev, action, gain, pan,
                                              &any_candidate_existed, &prior_existing_failed);
    /* Cache only definitive misses or successes without earlier transient failures. */
    if (prior_existing_failed || (!wav && any_candidate_existed))
        return;
    *entry = (character_path_entry){
        .action = ev->kind, .armor_tier = ev->armor_tier, .weapon_slot = ev->weapon_slot,
        .resolved = true, .path = wav
    };
    memcpy(entry->actor_id, ev->actor_id, sizeof entry->actor_id);
}

static bool event_spatial(const tod_game *g, const tod_game_audio_ev *ev,
                          uint8_t base_gain, uint8_t *out_gain, int8_t *out_pan)
{
    int64_t dx = (int64_t)ev->world_x - (int64_t)g->cam_x - g->canvas_w / 2;
    int64_t dy = (int64_t)ev->world_y - (int64_t)g->cam_y - g->canvas_h / 2;
    if (dx <= -1280 || dx >= 1280 || dy <= -1280 || dy >= 1280) return false;
    int64_t d2 = dx * dx + dy * dy;
    if (d2 >= 1280 * 1280) return false;
    int64_t pan = dx * 127 / 400;
    *out_pan = (int8_t)(pan < -100 ? -100 : pan > 100 ? 100 : pan);
    if (d2 <= 320 * 320) {
        *out_gain = base_gain;
    } else {
        unsigned lo = 320, hi = 1280;
        while (lo + 1 < hi) {
            unsigned mid = (lo + hi) / 2;
            if ((int64_t)mid * mid <= d2) lo = mid;
            else hi = mid;
        }
        unsigned gain = (unsigned)base_gain * (96000u - 85u * (lo - 320u)) / 96000u;
        *out_gain = (uint8_t)(gain < 10 ? 10 : gain);
    }
    return true;
}

static const char *find_spell_wav(const tod_vfs *vfs, const char *prefix)
{
    if (!prefix || !*prefix) return NULL;
    for (size_t i = 0; i < tod_vfs_count(vfs); ++i) {
        tod_vfs_stat st;
        if (!tod_vfs_entry_at(vfs, i, &st)) continue;
        size_t n = strlen(st.path);
        if (n >= 4 && path_starts(st.path, prefix) && path_starts(st.path + n - 4, ".wav"))
            return st.path;
    }
    return NULL;
}

static const char *spell_sound_path(const tod_vfs *vfs, const tod_game *g, uint8_t spell_id)
{
    size_t home = spell_id % SPELL_PATH_SLOTS;
    spell_path_entry *entry = &spell_paths[home];
    for (size_t i = 0; i < PATH_CACHE_PROBES; ++i) {
        spell_path_entry *candidate = &spell_paths[(home + i) % SPELL_PATH_SLOTS];
        if (!candidate->resolved) {
            entry = candidate;
            break;
        }
        if (candidate->spell_id == spell_id)
            return candidate->path;
    }

    const char *wav = spell_id < TOD_SPELL_COUNT ?
        find_spell_wav(vfs, g->spells.defs[spell_id].sound_dir) : NULL;
    if (!wav) wav = find_spell_wav(vfs, "Spells/Cast/");
    if (!wav) wav = find_spell_wav(vfs, "Spells/SoundsGeneral/");
    *entry = (spell_path_entry){.spell_id = spell_id, .resolved = true, .path = wav};
    return wav;
}

void tod_audio_consume_game_events(tod_audio_system *sys, tod_game *g)
{
    static const char *const sounds[] = {
        [TOD_AUD_EV_PICKUP] = "Items/Sounds/ItemPickUp.WAV",
        [TOD_AUD_EV_EQUIP] = "Items/Sounds/PlaceArmorLight.wav",
        [TOD_AUD_EV_POTION] = "Items/Sounds/FlippySound.WAV",
        [TOD_AUD_EV_DOOR] = button_click,
        [TOD_AUD_EV_PORTAL] = "Interface/Priest/Sounds/ShrineOffering.WAV",
        [TOD_AUD_EV_LEVEL_UP] = "Interface/Quests/Sounds/QuestCompleted.WAV",
        [TOD_AUD_EV_CUBE] = "Interface/Priest/Sounds/ShrineOffering.WAV"
    };
    static const char *const actions[] = {
        [TOD_AUD_EV_ATTACK] = "Attack", [TOD_AUD_EV_HIT] = "Hit", [TOD_AUD_EV_DEATH] = "Death"
    };
    if (!g)
        return;
    if (sys && sys->vfs) {
        if (sys->vfs != cached_vfs) {
            tod_audio_forget_game_paths(cached_vfs);
            cached_vfs = sys->vfs;
        }
        for (size_t i = 0; i < g->audio_event_count; ++i) {
            const tod_game_audio_ev *ev = &g->audio_events[i];
            unsigned kind = (unsigned)ev->kind;
            int8_t pan = 0;
            uint8_t gain = 100;
            bool positional = ev->kind == TOD_AUD_EV_ATTACK || ev->kind == TOD_AUD_EV_HIT ||
                ev->kind == TOD_AUD_EV_DEATH || ev->kind == TOD_AUD_EV_SPELL ||
                ev->kind == TOD_AUD_EV_DOOR || ev->kind == TOD_AUD_EV_PORTAL;
            if (positional && !event_spatial(g, ev, gain, &gain, &pan)) continue;
            if (ev->kind == TOD_AUD_EV_SPELL) {
                const char *wav = spell_sound_path(sys->vfs, g, ev->spell_id);
                if (wav) (void)play_sound(sys, wav, gain, pan);
            } else if (kind < sizeof actions / sizeof actions[0] && actions[kind])
                play_character_sound(sys, ev, actions[kind], gain, pan);
            else if (kind < sizeof sounds / sizeof sounds[0] && sounds[kind])
                (void)play_sound(sys, sounds[kind], gain, pan);
        }
    }
    if (g->quests.voice_pending && g->quests.voice_path[0]) {
        if (sys && sys->vfs)
            (void)tod_audio_play_vfs(sys, g->quests.voice_path, 95, 0);
        g->quests.voice_pending = false;
    }
    tod_game_clear_audio_events(g);
}

void tod_audio_play_menu_music(tod_audio_system *sys)
{
    if (sys && sys->vfs && tod_audio_play_music_vfs(sys, "Music/MenuLoop.mp3") != 0)
        (void)tod_audio_play_music_vfs(sys, "Music/Castle.mp3");
}

void tod_audio_tick_ambient(tod_audio_system *sys, const tod_game *g)
{
    if (!sys || !sys->vfs || !g || !g->tick || g->tick % 300 || g->quests.dlg_active)
        return;
    if (strstr(g->level_name, "Shrine") &&
        tod_audio_play_vfs(sys, "Interface/Priest/Sounds/ShrineOffering.WAV", 25, 0) >= 0)
        return;
    size_t count = 0;
    for (size_t i = 0; i < tod_vfs_count(sys->vfs); ++i) {
        tod_vfs_stat st;
        if (!tod_vfs_entry_at(sys->vfs, i, &st) || !st.path) continue;
        size_t n = strlen(st.path);
        if (n > 4 && (path_starts(st.path, "Spells/Shrine/") ||
                      path_starts(st.path, "Spells/SoundsGeneral/")) &&
            path_starts(st.path + n - 4, ".wav")) ++count;
    }
    if (!count) return;
    size_t selected = (g->tick / 300) % count;
    for (size_t i = 0; i < tod_vfs_count(sys->vfs); ++i) {
        tod_vfs_stat st;
        if (!tod_vfs_entry_at(sys->vfs, i, &st) || !st.path) continue;
        size_t n = strlen(st.path);
        if (n > 4 && (path_starts(st.path, "Spells/Shrine/") ||
                      path_starts(st.path, "Spells/SoundsGeneral/")) &&
            path_starts(st.path + n - 4, ".wav")) {
            if (selected-- == 0) {
                (void)tod_audio_play_vfs(sys, st.path, 25, 0);
                break;
            }
        }
    }
}
