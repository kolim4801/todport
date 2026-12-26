/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef TOD_AUDIO_H
#define TOD_AUDIO_H

#include "audio/audio_decode.h"
#include "vfs/vfs.h"

enum {
  TOD_AUDIO_MAX_VOICES = 16,
  TOD_AUDIO_CACHE_MAX_SLOTS = 64,
  TOD_AUDIO_CACHE_MAX_BYTES = 16u * 1024u * 1024u
};

typedef enum {
  TOD_AUDIO_REVERB_OFF = 0, TOD_AUDIO_REVERB_OUTDOOR,
  TOD_AUDIO_REVERB_STONE_HALL, TOD_AUDIO_REVERB_CAVERN,
  TOD_AUDIO_REVERB_DARK_SANCTUM, TOD_AUDIO_REVERB_COUNT
} tod_audio_reverb_preset;

typedef struct tod_audio_reverb {
  float buf[11576];
  float lp[8];
  unsigned idx[12];
} tod_audio_reverb;

typedef struct tod_audio_voice {
  const tod_audio_clip *clip;
  uint32_t pos;
  uint8_t gain;
  int8_t pan;
  bool loop;
  bool active;
} tod_audio_voice;

typedef struct tod_audio_mixer {
  int master, music, sfx;
  bool muted;
  tod_audio_voice voices[TOD_AUDIO_MAX_VOICES];
  const tod_audio_clip *music_clip;
  uint32_t music_pos;
  uint32_t music_fade;
  uint32_t music_fade_total;
  bool music_loop;
  const tod_audio_clip *fade_clip;
  uint32_t fade_pos;
  uint32_t fade_rem;
  uint32_t fade_total;
  bool fade_loop;
  tod_audio_reverb_preset reverb_preset;
  uint32_t reverb_silent_frames;
  tod_audio_reverb reverb;
} tod_audio_mixer;

typedef struct tod_audio_cache_slot {
  const char *path; /* Borrowed from VFS. */
  tod_audio_clip clip;
  uint64_t last_used;
} tod_audio_cache_slot;

typedef struct tod_audio_system {
  const tod_vfs *vfs;
  uint32_t dev; /* SDL_AudioDeviceID, or zero in null mode. */
  tod_audio_mixer mixer;
  tod_audio_cache_slot cache[TOD_AUDIO_CACHE_MAX_SLOTS];
  size_t cache_bytes;
  uint64_t cache_clock;
  tod_audio_clip music;
  tod_audio_clip prev_music;
  char music_path[256];
  void *music_loader;
} tod_audio_system;

const char *tod_audio_component(void);
void tod_audio_mixer_init(tod_audio_mixer *m);
void tod_audio_mixer_set_reverb(tod_audio_mixer *m, tod_audio_reverb_preset preset);
void tod_audio_set_reverb(tod_audio_system *sys, tod_audio_reverb_preset preset);
const char *tod_audio_reverb_name(tod_audio_reverb_preset preset);
tod_audio_reverb_preset tod_audio_reverb_for_level(const char *level_name);
void tod_audio_mixer_set_volumes(tod_audio_mixer *m, int master, int music, int sfx,
                                 bool muted);
/* Gain is 0..100 percent, pan is -100 (left) to +100 (right); both are clamped.
 * Returns 0 if played, 1 if the voice pool is full, or -1 for an empty clip. */
int tod_audio_mixer_play_clip(tod_audio_mixer *m, const tod_audio_clip *clip,
                             uint8_t gain, int8_t pan, bool loop);
/* Music clips are borrowed through the end of playback or crossfade.
 * Pass NULL to clear both tracks. */
void tod_audio_mixer_set_music(tod_audio_mixer *m, const tod_audio_clip *clip);
void tod_audio_mixer_set_music_ex(tod_audio_mixer *m, const tod_audio_clip *clip, bool loop);
void tod_audio_mixer_stop_clip(tod_audio_mixer *m, const tod_audio_clip *clip);
void tod_audio_mixer_mix(tod_audio_mixer *m, int16_t *out_stereo, uint32_t frames);

/* Keep the system at a fixed address and the VFS alive through shutdown.
 * Call the system API from one control thread. The SDL callback is synchronized
 * internally. A NULL VFS permits mixer-only use. */
int tod_audio_init(tod_audio_system *sys, const tod_vfs *vfs, bool open_device);
void tod_audio_shutdown(tod_audio_system *sys);
/* Call on the control thread to install decoded music and release retired clips. */
void tod_audio_poll(tod_audio_system *sys);
void tod_audio_set_volumes(tod_audio_system *sys, int master, int music, int sfx,
                           bool muted);
/* Gain and pan use the same clamped percentage ranges as mixer clips.
 * Returns 0 if played, 1 if the voice pool is full, or -1 on load/decode failure. */
int tod_audio_play_vfs(tod_audio_system *sys, const char *vfs_path, uint8_t gain,
                       int8_t pan);
int tod_audio_play_music_vfs(tod_audio_system *sys, const char *vfs_path);
void tod_audio_stop_music(tod_audio_system *sys);
int tod_audio_play_music_wav(tod_audio_system *sys, const uint8_t *wav, size_t len, bool loop);

#endif
