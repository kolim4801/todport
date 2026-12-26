/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "audio/audio.h"
#include "audio/audio_game.h"
#include "platform/platform.h"

#include <SDL.h>
#include <ctype.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

enum {
  MUSIC_FADE_FRAMES = TOD_AUDIO_RATE / 20,
  MUSIC_CROSSFADE_FRAMES = TOD_AUDIO_RATE / 4,
  STEREO_FRAME_BYTES = 2 * sizeof(int16_t)
};

typedef struct music_loader {
  const tod_vfs *vfs;
  SDL_Thread *thread;
  SDL_mutex *mutex;
  SDL_cond *cond;
  bool stopping;
  uint64_t request_gen;
  uint64_t ready_gen;
  char path[sizeof ((tod_audio_system *)0)->music_path];
  tod_audio_clip ready;
} music_loader;

static void music_loader_destroy(music_loader *loader);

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
  m->reverb_silent_frames = 0;
}

void tod_audio_mixer_set_reverb(tod_audio_mixer *m, tod_audio_reverb_preset preset)
{
  m->reverb_silent_frames = 0;
  if ((unsigned)preset >= TOD_AUDIO_REVERB_COUNT)
    preset = TOD_AUDIO_REVERB_OFF;
  if (m->reverb_preset != preset) {
    memset(&m->reverb, 0, sizeof m->reverb);
    m->reverb_preset = preset;
  }
}

const char *tod_audio_reverb_name(tod_audio_reverb_preset preset)
{
  static const char *const names[] = {"Off", "Outdoor", "Stone Hall", "Cavern", "Dark Sanctum"};
  return names[(unsigned)preset < TOD_AUDIO_REVERB_COUNT ? (unsigned)preset : 0];
}

static bool contains_case(const char *text, const char *word)
{
  if (!text) return false;
  for (; *text; ++text) {
    const char *a = text, *b = word;
    while (*a && *b && tolower((unsigned char)*a) == tolower((unsigned char)*b)) {
      ++a; ++b;
    }
    if (!*b) return true;
  }
  return false;
}

tod_audio_reverb_preset tod_audio_reverb_for_level(const char *level_name)
{
  static const char *const cavern[] = {"cave", "crypt", "dungeon", "catacomb", "mine", "sewer"};
  static const char *const sanctum[] = {"nether", "dark", "throne", "boss", "zanshin"};
  static const char *const outdoor[] = {"wilder", "village", "outside", "courtyard", "forest", "road"};
  for (size_t i = 0; i < sizeof cavern / sizeof cavern[0]; ++i)
    if (contains_case(level_name, cavern[i])) return TOD_AUDIO_REVERB_CAVERN;
  for (size_t i = 0; i < sizeof sanctum / sizeof sanctum[0]; ++i)
    if (contains_case(level_name, sanctum[i])) return TOD_AUDIO_REVERB_DARK_SANCTUM;
  for (size_t i = 0; i < sizeof outdoor / sizeof outdoor[0]; ++i)
    if (contains_case(level_name, outdoor[i])) return TOD_AUDIO_REVERB_OUTDOOR;
  return TOD_AUDIO_REVERB_STONE_HALL;
}

static float flush_small(float v)
{
  return v > -1e-20f && v < 1e-20f ? 0.0f : v;
}

static float reverb_channel(tod_audio_reverb *r, unsigned channel, float input,
                            float feedback, float damp)
{
  static const unsigned lengths[12] = {1116, 1188, 1277, 1356, 1139, 1211, 1300, 1379,
                                       225, 556, 248, 579};
  static const unsigned offsets[12] = {0, 1116, 2304, 3581, 4937, 6076, 7287, 8587,
                                       9966, 10191, 10747, 10995};
  float sum = 0.0f;
  for (unsigned n = channel * 4; n < channel * 4 + 4; ++n) {
    float *delay = r->buf + offsets[n];
    float out = delay[r->idx[n]];
    r->lp[n] = flush_small(out * (1.0f - damp) + r->lp[n] * damp);
    delay[r->idx[n]] = flush_small(input + r->lp[n] * feedback);
    if (++r->idx[n] == lengths[n]) r->idx[n] = 0;
    sum += out;
  }
  for (unsigned n = 8 + channel * 2; n < 10 + channel * 2; ++n) {
    float *delay = r->buf + offsets[n];
    float delayed = delay[r->idx[n]];
    delay[r->idx[n]] = flush_small(sum + delayed * 0.5f);
    sum = flush_small(-sum + delayed);
    if (++r->idx[n] == lengths[n]) r->idx[n] = 0;
  }
  return sum;
}

static int16_t limit_sample(float value)
{
  float magnitude = value < 0.0f ? -value : value;
  if (magnitude > 24576.0f) {
    float excess = (magnitude - 24576.0f) / 8191.0f;
    magnitude = 24576.0f + 8191.0f * excess / (1.0f + excess);
    value = value < 0.0f ? -magnitude : magnitude;
  }
  if (value > INT16_MAX) value = INT16_MAX;
  if (value < INT16_MIN) value = INT16_MIN;
  return (int16_t)value;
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
  tod_audio_mixer_set_music_ex(m, clip, true);
}

void tod_audio_mixer_set_music_ex(tod_audio_mixer *m, const tod_audio_clip *clip, bool loop)
{
  if (!clip || !clip->samples || !clip->frame_count) {
    clip = NULL;
    m->fade_clip = NULL;
    m->fade_rem = 0;
  } else if (m->music_clip && m->music_clip != clip) {
    m->fade_clip = m->music_clip;
    m->fade_pos = m->music_pos;
    m->fade_loop = m->music_loop;
    m->fade_total = MUSIC_CROSSFADE_FRAMES;
    uint32_t total = m->music_fade_total ? m->music_fade_total : MUSIC_FADE_FRAMES;
    m->fade_rem = (m->music_fade < total)
      ? (uint32_t)((uint64_t)m->fade_total * m->music_fade / total)
      : m->fade_total;
    if (m->fade_rem == 0) m->fade_clip = NULL;
  } else if (m->fade_clip == clip) {
    m->fade_clip = NULL;
    m->fade_rem = 0;
  }
  m->fade_total = m->fade_clip ? MUSIC_CROSSFADE_FRAMES : 0;
  m->music_clip = clip;
  m->music_pos = 0;
  m->music_fade = 0;
  m->music_fade_total = m->fade_clip ? MUSIC_CROSSFADE_FRAMES : MUSIC_FADE_FRAMES;
  m->music_loop = loop;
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
  int fade_in_frames = m->music_fade_total ? (int)m->music_fade_total : MUSIC_FADE_FRAMES;
  bool reverb_enabled = m->reverb_preset != TOD_AUDIO_REVERB_OFF;
  float sfx_bus_gain = (float)(master * m->sfx) / 10000.0f;
  int64_t voice_scale[TOD_AUDIO_MAX_VOICES][2];
  bool any_sfx = false;
  for (size_t i = 0; i < TOD_AUDIO_MAX_VOICES; ++i) {
    const tod_audio_voice *voice = &m->voices[i];
    if (!voice->active) continue;
    any_sfx = true;
    int gain = clamp(voice->gain, 0, 100);
    int pan = clamp(voice->pan, -100, 100);
    int64_t scale = reverb_enabled ? gain : (int64_t)master * m->sfx * gain;
    voice_scale[i][0] = scale * (pan <= 0 ? 100 : 100 - pan);
    voice_scale[i][1] = scale * (pan >= 0 ? 100 : 100 + pan);
  }
  for (uint32_t frame = 0; frame < frames; ++frame) {
    int32_t left = 0, right = 0;
    if (m->music_clip) {
      const int16_t *sample = m->music_clip->samples + (size_t)m->music_pos * 2;
      int scale = music_scale;
      if (m->music_fade < (uint32_t)fade_in_frames)
        scale = music_scale * (int)m->music_fade++ / fade_in_frames;
      left = sample[0] * scale / 10000;
      right = sample[1] * scale / 10000;
      if (++m->music_pos == m->music_clip->frame_count) {
        m->music_pos = 0;
        if (!m->music_loop) m->music_clip = NULL;
      }
    }
    if (m->fade_clip) {
      const int16_t *sample = m->fade_clip->samples + (size_t)m->fade_pos * 2;
      int scale = music_scale * (int)m->fade_rem / (int)m->fade_total;
      left += sample[0] * scale / 10000;
      right += sample[1] * scale / 10000;
      if (++m->fade_pos == m->fade_clip->frame_count) {
        m->fade_pos = 0;
        if (!m->fade_loop) m->fade_clip = NULL;
      }
      if (--m->fade_rem == 0) m->fade_clip = NULL;
    }
    int32_t mus_l = left, mus_r = right;
    if (reverb_enabled) left = right = 0;
    for (size_t i = 0; i < TOD_AUDIO_MAX_VOICES; ++i) {
      tod_audio_voice *voice = &m->voices[i];
      if (!voice->active)
        continue;
      const int16_t *sample = voice->clip->samples + (size_t)voice->pos * 2;
      int64_t divisor = reverb_enabled ? 100LL * 100 : 100LL * 100 * 100 * 100;
      left += (int32_t)(sample[0] * voice_scale[i][0] / divisor);
      right += (int32_t)(sample[1] * voice_scale[i][1] / divisor);
      if (++voice->pos == voice->clip->frame_count) {
        if (voice->loop)
          voice->pos = 0;
        else
          *voice = (tod_audio_voice){0};
      }
    }
    if (!reverb_enabled) {
      *out_stereo++ = (int16_t)clamp(left, INT16_MIN, INT16_MAX);
      *out_stereo++ = (int16_t)clamp(right, INT16_MIN, INT16_MAX);
    } else {
      static const float feedback[] = {0.0f, 0.45f, 0.72f, 0.84f, 0.88f};
      static const float damp[] = {0.0f, 0.30f, 0.40f, 0.55f, 0.45f};
      static const float wet[] = {0.0f, 0.14f, 0.28f, 0.40f, 0.46f};
      unsigned p = (unsigned)m->reverb_preset;
      float l = 0.0f, r = 0.0f;
      if (any_sfx || m->reverb_silent_frames < 2048u) {
        l = reverb_channel(&m->reverb, 0, left * (1.0f / 32768.0f), feedback[p], damp[p]);
        r = reverb_channel(&m->reverb, 1, right * (1.0f / 32768.0f), feedback[p], damp[p]);
        if (!any_sfx && fabsf(l) < 1e-5f && fabsf(r) < 1e-5f)
          ++m->reverb_silent_frames;
        else
          m->reverb_silent_frames = 0;
      }
      *out_stereo++ = limit_sample(sfx_bus_gain * ((float)left + l * wet[p] * 32768.0f) + (float)mus_l);
      *out_stereo++ = limit_sample(sfx_bus_gain * ((float)right + r * wet[p] * 32768.0f) + (float)mus_r);
    }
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
  music_loader_destroy(sys->music_loader);
  tod_audio_forget_game_paths(sys->vfs);
  if (sys->dev) {
    SDL_CloseAudioDevice(sys->dev);
    SDL_QuitSubSystem(SDL_INIT_AUDIO);
  }
  for (size_t i = 0; i < TOD_AUDIO_CACHE_MAX_SLOTS; ++i)
    tod_audio_clip_free(&sys->cache[i].clip);
  tod_audio_clip_free(&sys->music);
  tod_audio_clip_free(&sys->prev_music);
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

void tod_audio_set_reverb(tod_audio_system *sys, tod_audio_reverb_preset preset)
{
  if (!sys) return;
  lock_audio(sys);
  tod_audio_mixer_set_reverb(&sys->mixer, preset);
  unlock_audio(sys);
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

static int SDLCALL decode_music(void *arg)
{
  music_loader *loader = arg;
  uint64_t gen = 0;
  SDL_LockMutex(loader->mutex);
  while (!loader->stopping) {
    if (!loader->path[0] || gen == loader->request_gen) {
      SDL_CondWait(loader->cond, loader->mutex);
      continue;
    }

    char path[sizeof loader->path];
    memcpy(path, loader->path, sizeof path);
    gen = loader->request_gen;
    SDL_UnlockMutex(loader->mutex);
    tod_audio_clip clip = {0};
    int status = decode_vfs(loader->vfs, path, &clip);
    SDL_LockMutex(loader->mutex);
    if (!loader->stopping && gen == loader->request_gen) {
      if (status == 0) {
        loader->ready = clip;
        loader->ready_gen = gen;
        continue;
      }
      loader->path[0] = '\0';
    }
    SDL_UnlockMutex(loader->mutex);
    tod_audio_clip_free(&clip);
    SDL_LockMutex(loader->mutex);
  }
  SDL_UnlockMutex(loader->mutex);
  return 0;
}

static void music_loader_destroy(music_loader *loader)
{
  if (!loader) return;
  if (loader->thread) {
    SDL_LockMutex(loader->mutex);
    loader->stopping = true;
    SDL_CondSignal(loader->cond);
    SDL_UnlockMutex(loader->mutex);
    SDL_WaitThread(loader->thread, NULL);
  }
  tod_audio_clip_free(&loader->ready);
  SDL_DestroyCond(loader->cond);
  SDL_DestroyMutex(loader->mutex);
  free(loader);
}

static music_loader *music_loader_create(const tod_vfs *vfs)
{
  music_loader *loader = calloc(1, sizeof *loader);
  if (!loader) return NULL;
  loader->vfs = vfs;
  loader->mutex = SDL_CreateMutex();
  loader->cond = SDL_CreateCond();
  if (loader->mutex && loader->cond)
    loader->thread = SDL_CreateThread(decode_music, "tod-music", loader);
  if (loader->thread) return loader;
  music_loader_destroy(loader);
  return NULL;
}

static void cancel_music_load(music_loader *loader)
{
  if (!loader) return;
  SDL_LockMutex(loader->mutex);
  ++loader->request_gen;
  loader->path[0] = '\0';
  tod_audio_clip ready = loader->ready;
  loader->ready = (tod_audio_clip){0};
  SDL_UnlockMutex(loader->mutex);
  tod_audio_clip_free(&ready);
}

static void install_music(tod_audio_system *sys, tod_audio_clip clip,
                          const char *path, bool loop)
{
  tod_audio_clip retired = {0};
  lock_audio(sys);
  tod_audio_clip previous = sys->music;
  /* Use a distinct address until the mixer has saved the outgoing track. */
  tod_audio_mixer_set_music_ex(&sys->mixer, &clip, loop);
  if (sys->mixer.fade_clip == &sys->music) {
    retired = sys->prev_music;
    sys->prev_music = previous;
    previous = (tod_audio_clip){0};
    sys->mixer.fade_clip = &sys->prev_music;
  }
  sys->music = clip;
  sys->mixer.music_clip = &sys->music;
  memcpy(sys->music_path, path, strlen(path) + 1);
  unlock_audio(sys);
  tod_audio_clip_free(&previous);
  tod_audio_clip_free(&retired);
}

void tod_audio_poll(tod_audio_system *sys)
{
  if (!sys) return;
  music_loader *loader = sys->music_loader;
  if (loader && SDL_TryLockMutex(loader->mutex) == 0) {
    tod_audio_clip ready = {0};
    char path[sizeof loader->path];
    if (loader->ready.samples && loader->ready_gen == loader->request_gen) {
      ready = loader->ready;
      loader->ready = (tod_audio_clip){0};
      memcpy(path, loader->path, sizeof path);
      loader->path[0] = '\0';
    }
    SDL_UnlockMutex(loader->mutex);
    if (ready.samples)
      install_music(sys, ready, path, true);
  }

  if (sys->prev_music.samples) {
    lock_audio(sys);
    bool fade_finished = sys->mixer.fade_clip == NULL;
    unlock_audio(sys);
    if (fade_finished)
      tod_audio_clip_free(&sys->prev_music);
  }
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
  if (!sys || !tod_vfs_stat_path(sys->vfs, vfs_path, &stat))
    return -1;
  size_t len = strlen(stat.path);
  if (len >= sizeof(sys->music_path))
    return -1;
  if (strcmp(sys->music_path, stat.path) == 0) {
    cancel_music_load(sys->music_loader);
    return 0;
  }

  if (sys->dev) {
    music_loader *loader = sys->music_loader;
    if (!loader) {
      sys->music_loader = loader = music_loader_create(sys->vfs);
      if (!loader) return -1;
    }
    tod_audio_clip ready = {0};
    SDL_LockMutex(loader->mutex);
    if (strcmp(loader->path, stat.path) != 0) {
      ready = loader->ready;
      loader->ready = (tod_audio_clip){0};
      memcpy(loader->path, stat.path, len + 1);
      ++loader->request_gen;
      SDL_CondSignal(loader->cond);
    }
    SDL_UnlockMutex(loader->mutex);
    tod_audio_clip_free(&ready);
    return 0;
  }

  tod_audio_clip clip;
  if (decode_vfs(sys->vfs, stat.path, &clip) != 0)
    return -1;
  install_music(sys, clip, stat.path, true);
  return 0;
}

void tod_audio_stop_music(tod_audio_system *sys)
{
  if (!sys) return;
  cancel_music_load(sys->music_loader);
  lock_audio(sys);
  tod_audio_mixer_set_music(&sys->mixer, NULL);
  sys->music_path[0] = '\0';
  unlock_audio(sys);
  tod_audio_clip_free(&sys->music);
  tod_audio_clip_free(&sys->prev_music);
}

int tod_audio_play_music_wav(tod_audio_system *sys, const uint8_t *wav, size_t len, bool loop)
{
  tod_audio_clip clip;
  if (!sys) return -1;
  cancel_music_load(sys->music_loader);
  if (!wav || tod_audio_decode_wav(wav, len, &clip) != 0) return -1;
  install_music(sys, clip, "", loop);
  return 0;
}
