/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef TOD_AUDIO_GAME_H
#define TOD_AUDIO_GAME_H

#include "audio/audio.h"
#include "sim/game.h"

enum {
    TOD_AUDIO_REVERB_MODE_AUTO = 0, TOD_AUDIO_REVERB_MODE_HALL,
    TOD_AUDIO_REVERB_MODE_CAVERN, TOD_AUDIO_REVERB_MODE_OUTDOOR,
    TOD_AUDIO_REVERB_MODE_SANCTUM, TOD_AUDIO_REVERB_MODE_OFF,
    TOD_AUDIO_REVERB_MODE_COUNT
};
void tod_audio_apply_level_reverb(tod_audio_system *sys, const char *level_name, int mode);
const char *tod_audio_reverb_mode_name(int mode);
int tod_audio_reverb_mode_parse(const char *name);

void tod_audio_play_menu_music(tod_audio_system *sys);
void tod_audio_tick_ambient(tod_audio_system *sys, const tod_game *g);
void tod_audio_play_ui_click(tod_audio_system *sys, bool select);
void tod_audio_play_level_music(tod_audio_system *sys, const tod_world_ini *ini,
                                const char *level_name);
void tod_audio_consume_game_events(tod_audio_system *sys, tod_game *g);
/* Drop borrowed paths when the audio system releases its VFS. */
void tod_audio_forget_game_paths(const tod_vfs *vfs);

#endif
