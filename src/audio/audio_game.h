/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef TOD_AUDIO_GAME_H
#define TOD_AUDIO_GAME_H

#include "audio/audio.h"
#include "sim/game.h"

void tod_audio_play_ui_click(tod_audio_system *sys, bool select);
void tod_audio_play_level_music(tod_audio_system *sys, const tod_world_ini *ini,
                                const char *level_name);
void tod_audio_consume_game_events(tod_audio_system *sys, tod_game *g);

#endif
