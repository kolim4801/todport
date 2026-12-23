/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "audio/audio_game.h"
#include "vfs/vfs_hash.h"

#include <stdio.h>
#include <string.h>

static const char button_click[] = "Interface/Sounds/ButtonClick.wav";

static bool path_starts(const char *path, const char *prefix)
{
    for (; *prefix; ++prefix, ++path)
        if (tod_vfs_normalize_path_byte((unsigned char)*path) !=
            tod_vfs_normalize_path_byte((unsigned char)*prefix))
            return false;
    return true;
}

static bool play_sound(tod_audio_system *sys, const char *path, int8_t pan)
{
    return tod_audio_play_vfs(sys, path, 100, pan) >= 0;
}

void tod_audio_play_ui_click(tod_audio_system *sys, bool select)
{
    if (sys && sys->vfs)
        (void)play_sound(sys, select ? "Interface/Sounds/MenuItemSelect.WAV" : button_click, 0);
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

static const char *find_character_wav(const tod_vfs *vfs, const char *dir, const char *anim,
                                      const tod_game_audio_ev *ev)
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
    size_t best = sizeof folders / sizeof folders[0];
    const char *path = NULL;
    size_t count = tod_vfs_count(vfs);
    for (size_t i = 0; i < count && best > 0; ++i) {
        tod_vfs_stat stat;
        if (!tod_vfs_entry_at(vfs, i, &stat) || !path_starts(stat.path, root))
            continue;
        const char *relative = stat.path + root_len;
        size_t len = strlen(relative);
        if (len <= 4 || !path_starts(relative + len - 4, ".wav"))
            continue;
        for (size_t rank = 0; rank < best; ++rank) {
            if (path_starts(relative, folders[rank])) {
                best = rank;
                path = stat.path;
                break;
            }
        }
    }
    return path;
}

static void play_character_sound(tod_audio_system *sys, const tod_game_audio_ev *ev,
                                 const char *action, int8_t pan)
{
    if (!ev->actor_id[0])
        return;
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
        if (play_sound(sys, slot->sound, pan))
            return;
        snprintf(path, sizeof path, "Characters/%s/%s", dir, slot->sound);
        if (play_sound(sys, path, pan))
            return;
    }
    snprintf(path, sizeof path, "Characters/%s/Sounds/%s.wav", dir, action);
    if (play_sound(sys, path, pan))
        return;
    snprintf(path, sizeof path, "Characters/%s/%s.wav", dir, action);
    if (play_sound(sys, path, pan))
        return;

    char default_anim[TOD_CHAR_ANIM_DIR_MAX];
    snprintf(default_anim, sizeof default_anim, "ANIM_%s", action);
    const char *wav = find_character_wav(sys->vfs, dir, slot ? slot->anim_dir : default_anim, ev);
    if (wav)
        (void)play_sound(sys, wav, pan);
}

static int8_t event_pan(const tod_game *g, const tod_game_audio_ev *ev)
{
    const int64_t centered_x = (int64_t)ev->world_x - g->canvas_w / 2;
    const int64_t limit = (100 * 400 + 126) / 127;
    if (g->cam_x <= centered_x - limit)
        return 100;
    if (g->cam_x >= centered_x + limit)
        return -100;
    return (int8_t)((centered_x - g->cam_x) * 127 / 400);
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
        for (size_t i = 0; i < g->audio_event_count; ++i) {
            const tod_game_audio_ev *ev = &g->audio_events[i];
            unsigned kind = (unsigned)ev->kind;
            int8_t pan = event_pan(g, ev);
            if (kind < sizeof actions / sizeof actions[0] && actions[kind])
                play_character_sound(sys, ev, actions[kind], pan);
            else if (kind < sizeof sounds / sizeof sounds[0] && sounds[kind])
                (void)play_sound(sys, sounds[kind], pan);
        }
    }
    tod_game_clear_audio_events(g);
}
