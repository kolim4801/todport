/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "audio/audio.h"
#include "platform/platform.h"

#include <SDL.h>
#include <stdlib.h>
#include <string.h>

enum { MUSIC_FADE_FRAMES = TOD_AUDIO_RATE / 20, STEREO_FRAME_BYTES = 2 * sizeof(int16_t) };

const char *tod_audio_component(void)
{
  return "audio";
}

static int clamp(int value, int lo, int hi)
{
  if (value < lo)
    return lo;
  if (value > hi)
    return hi;
  return value;
}

void tod_audio_mixer_init(tod_audio_mixer *m)
{
  *m = (tod_audio_mixer){.master = 80, .music = 70, .sfx = 90};
}

void tod_audio_mixer_set_volumes(tod_audio_mixer *m, int master, int music, int sfx,
                                 bool muted)
{
  m->master = clamp(master, 0, 100);
  m->music = clamp(music, 0, 100);
  m->sfx = clamp(sfx, 0, 100);
  m->muted = muted;
}

int tod_audio_mixer_play_clip(tod_audio_mixer *m, const tod_audio_clip *clip,
                             uint8_t gain, int8_t pan, bool loop)
{
  if (!clip || !clip->samples || !clip->frame_count)
    return -1;
  for (size_t i = 0; i < TOD_AUDIO_MAX_VOICES; ++i) {
    if (!m->voices[i].active) {
      m->voices[i] = (tod_audio_voice){
        .clip = clip, .gain = (uint8_t)clamp(gain, 0, 100),
        .pan = (int8_t)clamp(pan, -100, 100), .loop = loop, .active = true
      };
      return 0;
    }
  }
  return 1;
}

void tod_audio_mixer_set_music(tod_audio_mixer *m, const tod_audio_clip *clip)
{
  m->music_clip = clip && clip->samples && clip->frame_count ? clip : NULL;
  m->music_pos = 0;
  m->music_fade = 0;
}

void tod_audio_mixer_stop_clip(tod_audio_mixer *m, const tod_audio_clip *clip)
{
  for (size_t i = 0; i < TOD_AUDIO_MAX_VOICES; ++i) {
    if (m->voices[i].clip == clip)
      m->voices[i] = (tod_audio_voice){0};
  }
}

void tod_audio_mixer_mix(tod_audio_mixer *m, int16_t *out_stereo, uint32_t frames)
{
  int master = m->muted ? 0 : m->master;
  int music_scale = master * m->music;
  int64_t voice_scale[TOD_AUDIO_MAX_VOICES][2];
  for (size_t i = 0; i < TOD_AUDIO_MAX_VOICES; ++i) {
    const tod_audio_voice *voice = &m->voices[i];
    int gain = clamp(voice->gain, 0, 100);
    int pan = clamp(voice->pan, -100, 100);
    int64_t scale = (int64_t)master * m->sfx * gain;
    voice_scale[i][0] = scale * (pan <= 0 ? 100 : 100 - pan);
    voice_scale[i][1] = scale * (pan >= 0 ? 100 : 100 + pan);
  }
  for (uint32_t frame = 0; frame < frames; ++frame) {
    int32_t left = 0, right = 0;
    if (m->music_clip) {
      const int16_t *sample = m->music_clip->samples + (size_t)m->music_pos * 2;
      int scale = music_scale;
      if (m->music_fade < MUSIC_FADE_FRAMES)
        scale = music_scale * (int)m->music_fade++ / MUSIC_FADE_FRAMES;
      left = sample[0] * scale / 10000;
      right = sample[1] * scale / 10000;
      if (++m->music_pos == m->music_clip->frame_count)
        m->music_pos = 0;
    }
    for (size_t i = 0; i < TOD_AUDIO_MAX_VOICES; ++i) {
      tod_audio_voice *voice = &m->voices[i];
      if (!voice->active)
        continue;
      const int16_t *sample = voice->clip->samples + (size_t)voice->pos * 2;
      left += (int32_t)(sample[0] * voice_scale[i][0] / (100LL * 100 * 100 * 100));
      right += (int32_t)(sample[1] * voice_scale[i][1] / (100LL * 100 * 100 * 100));
      if (++voice->pos == voice->clip->frame_count) {
        if (voice->loop)
          voice->pos = 0;
        else
          *voice = (tod_audio_voice){0};
      }
    }
    *out_stereo++ = (int16_t)clamp(left, INT16_MIN, INT16_MAX);
    *out_stereo++ = (int16_t)clamp(right, INT16_MIN, INT16_MAX);
  }
}

static void SDLCALL audio_callback(void *userdata, Uint8 *stream, int len)
{
  tod_audio_system *sys = userdata;
  tod_audio_mixer_mix(&sys->mixer, (int16_t *)stream, (uint32_t)len / STEREO_FRAME_BYTES);
}

int tod_audio_init(tod_audio_system *sys, const tod_vfs *vfs, bool open_device)
{
  if (!sys)
    return -1;

  *sys = (tod_audio_system){.vfs = vfs};
  tod_audio_mixer_init(&sys->mixer);
  if (!open_device)
    return 0;

  if (SDL_InitSubSystem(SDL_INIT_AUDIO) != 0) {
    tod_log(TOD_LOG_WARN, "audio: SDL_InitSubSystem failed: %s", SDL_GetError());
    return 0;
  }
  SDL_AudioSpec want = {
    .freq = TOD_AUDIO_RATE, .format = AUDIO_S16SYS, .channels = 2, .samples = 1024,
    .callback = audio_callback, .userdata = sys
  };
  SDL_AudioSpec have;
  sys->dev = SDL_OpenAudioDevice(NULL, 0, &want, &have, 0);
  if (sys->dev)
    SDL_PauseAudioDevice(sys->dev, 0);
  else {
    tod_log(TOD_LOG_WARN, "audio: SDL_OpenAudioDevice failed: %s", SDL_GetError());
    SDL_QuitSubSystem(SDL_INIT_AUDIO);
  }
  return 0;
}

void tod_audio_shutdown(tod_audio_system *sys)
{
  if (!sys)
    return;
  if (sys->dev) {
    SDL_CloseAudioDevice(sys->dev);
    SDL_QuitSubSystem(SDL_INIT_AUDIO);
  }
  for (size_t i = 0; i < TOD_AUDIO_CACHE_MAX_SLOTS; ++i)
    tod_audio_clip_free(&sys->cache[i].clip);
  tod_audio_clip_free(&sys->music);
  *sys = (tod_audio_system){0};
}

static void lock_audio(const tod_audio_system *sys)
{
  if (sys->dev)
    SDL_LockAudioDevice(sys->dev);
}

static void unlock_audio(const tod_audio_system *sys)
{
  if (sys->dev)
    SDL_UnlockAudioDevice(sys->dev);
}

void tod_audio_set_volumes(tod_audio_system *sys, int master, int music, int sfx,
                           bool muted)
{
  lock_audio(sys);
  tod_audio_mixer_set_volumes(&sys->mixer, master, music, sfx, muted);
  unlock_audio(sys);
}

static int decode_vfs(const tod_vfs *vfs, const char *path, tod_audio_clip *clip)
{
  uint8_t *data;
  size_t len;
  if (tod_vfs_read_all(vfs, path, TOD_LOT_MAX_RAW_BYTES, &data, &len) != TOD_VFS_OK)
    return -1;
  int status = tod_audio_decode_auto(data, len, clip);
  free(data);
  return status;
}

static size_t clip_bytes(const tod_audio_clip *clip)
{
  return (size_t)clip->frame_count * STEREO_FRAME_BYTES;
}

/* Requires the device lock. Entries stay at stable addresses until eviction. */
static tod_audio_cache_slot *make_cache_room(tod_audio_system *sys, size_t bytes)
{
  for (;;) {
    tod_audio_cache_slot *empty = NULL, *oldest = NULL;
    for (size_t i = 0; i < TOD_AUDIO_CACHE_MAX_SLOTS; ++i) {
      tod_audio_cache_slot *slot = &sys->cache[i];
      if (!slot->path)
        empty = slot;
      else if (!oldest || slot->last_used < oldest->last_used)
        oldest = slot;
    }
    if (empty && bytes <= TOD_AUDIO_CACHE_MAX_BYTES - sys->cache_bytes)
      return empty;

    tod_audio_mixer_stop_clip(&sys->mixer, &oldest->clip);
    sys->cache_bytes -= clip_bytes(&oldest->clip);
    tod_audio_clip_free(&oldest->clip);
    oldest->path = NULL;
  }
}

int tod_audio_play_vfs(tod_audio_system *sys, const char *vfs_path, uint8_t gain,
                       int8_t pan)
{
  tod_vfs_stat stat;
  if (!tod_vfs_stat_path(sys->vfs, vfs_path, &stat))
    return -1;

  /* Only the control thread accesses cache metadata. */
  for (size_t i = 0; i < TOD_AUDIO_CACHE_MAX_SLOTS; ++i) {
    tod_audio_cache_slot *slot = &sys->cache[i];
    if (slot->path && strcmp(slot->path, stat.path) == 0) {
      lock_audio(sys);
      slot->last_used = ++sys->cache_clock;
      int status = tod_audio_mixer_play_clip(&sys->mixer, &slot->clip, gain, pan, false);
      unlock_audio(sys);
      return status;
    }
  }

  tod_audio_clip clip;
  if (decode_vfs(sys->vfs, stat.path, &clip) != 0)
    return -1;
  size_t bytes = clip_bytes(&clip);
  if (bytes > TOD_AUDIO_CACHE_MAX_BYTES) {
    tod_audio_clip_free(&clip);
    return -1;
  }

  lock_audio(sys);
  tod_audio_cache_slot *slot = make_cache_room(sys, bytes);
  *slot = (tod_audio_cache_slot){stat.path, clip, ++sys->cache_clock};
  sys->cache_bytes += bytes;
  int status = tod_audio_mixer_play_clip(&sys->mixer, &slot->clip, gain, pan, false);
  unlock_audio(sys);
  return status;
}

int tod_audio_play_music_vfs(tod_audio_system *sys, const char *vfs_path)
{
  tod_vfs_stat stat;
  if (!tod_vfs_stat_path(sys->vfs, vfs_path, &stat))
    return -1;
  size_t len = strlen(stat.path);
  if (len >= sizeof(sys->music_path))
    return -1;
  if (strcmp(sys->music_path, stat.path) == 0)
    return 0;

  tod_audio_clip clip;
  if (decode_vfs(sys->vfs, stat.path, &clip) != 0)
    return -1;
  lock_audio(sys);
  tod_audio_clip previous = sys->music;
  sys->music = clip;
  memcpy(sys->music_path, stat.path, len + 1);
  tod_audio_mixer_set_music(&sys->mixer, &sys->music);
  unlock_audio(sys);
  tod_audio_clip_free(&previous);
  return 0;
}
