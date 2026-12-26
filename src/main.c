/* SPDX-License-Identifier: GPL-3.0-or-later */
/* todport engine entry point — L0-2 platform slice: SDL2 window + fixed-tick
 * loop (provisional 30 Hz, final rate via RE / OPEN-018), logging and the
 * settings INI reader; L0-3 adds the render presenter (GLES2 with software
 * AUTO-fallback) fed by the SDL-free scene list. `--ticks N` is the headless
 * smoke hook the L0-7 board gate reuses; L0-5 adds the determinism gate
 * `--replay N --seed S`: N ticks of the deterministic sim under the
 * seed-derived input script, printing the FNV-1a/64 state digest. */
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <SDL.h>
#ifdef _WIN32
#include <direct.h>
#include <io.h>
#define getcwd _getcwd
#else
#include <unistd.h>
#endif

#include "core/core.h"
#include "ai/ai.h"
#include "audio/audio_game.h"
#include "input/input.h"
#include "fmt/bink.h"
#include "sim/orig_save.h"
#include "platform/platform.h"
#include "render/render.h"
#include "render/world_view.h"
#include "sim/endgame.h"
#include "sim/game.h"
#include "sim/mod_overlay.h"
#include "sim/sim.h"
#include "vfs/vfs.h"

/* Engine defaults when settings.ini is absent: lowest native 2001 resolution (800x600). */
#define TOD_DEFAULT_WIDTH 800
#define TOD_DEFAULT_HEIGHT 600
#define TOD_START_LEVEL "Citadel1_Shrine"
#define TOD_QUICKSAVE "todport_quicksave.todsav"
#define TOD_AUTOSAVE "todport_autosave.todsav"
#define TOD_SLOT_PREFIX "todport_slot"
#define TOD_SAVE_EXT ".todsav"

typedef struct {
  int width, height, fullscreen, coop_players;
  int pause_unfocused;
  bool fullscreen_exclusive;
  int audio_master, audio_music, audio_sfx, audio_reverb;
  bool audio_mute, no_audio;
  tod_display_mode display;
  tod_prompts_mode prompts_mode;
  int scale;
  int fps_cap;
  bool vsync, bloom, enhanced, auto_loot;
  tod_difficulty difficulty;
  const char *patch3, *mod_dir, *start_level, *profile_dir;
  bool endgame, hardcore, skip_title;
  const char *import_orig_save;
  unsigned long long endgame_seed;
  uint32_t start_depth;
} launch_opts;

static void usage(const char *argv0)
{
  printf("todport %s — Throne of Darkness clean-room port\n\n"
         "usage: %s [--settings PATH] [--ticks N] [--replay N] [--seed S]\n"
         "          [--log-level debug|info|warn|error]\n"
         "  --settings PATH  load an alternative settings INI (default: settings.ini)\n"
         "  --ticks N        headless: run exactly N fixed ticks without a window, exit\n"
         "  --bench-fps N    benchmark N uncapped rendered frames\n"
         "  --replay N       headless determinism gate: N sim ticks under the seed-\n"
         "                   derived input script, print the FNV-1a/64 state digest\n"
         "  --seed S         replay and play seed, 0..2^64-1 (default 1)\n"
         "  --log-level L    minimum log level (default: info)\n"
         "  --version        print version and exit\n"
         "  --gamedir PATH   play from this installation (default: settings game.dir)\n"
         "  --patch3 PATH    mount a Patch3.lot overlay last\n"
         "  --coop N         local player count, clamped to 1..4 (default 1)\n"
         "  --difficulty D   base|easy|medium|hard (default base)\n"
         "  --mod-dir PATH   extracted Aklimovich v1.8 tier directory root\n"
         "  --endgame        enable procedural endgame\n"
         "  --endgame-seed N world seed (default: --seed)\n"
         "  --depth N        starting endgame depth (default 1)\n"
         "  --hardcore       enable endgame permadeath\n"
         "  --profile-dir PATH  persist the softcore or hardcore endgame profile\n"
         "  --width N        override canvas width (320..4096, default 800)\n"
         "  --height N       override canvas height (240..4096, default 600)\n"
         "  --display MODE   playable display: sharp|linear|sharp2x|crt (default sharp2x)\n"
         "  --classic        start with Classic (2001) graphics\n"
         "  --scale N        playable window scale, clamped to 1..8 (default 1)\n"
         "  --no-vsync       disable vsync for accelerated rendering\n"
         "  --fps-cap N      cap playable frame rate at 0..360 (0 = automatic)\n"
         "  --no-bloom       disable bloom (Ctrl+F11 toggles it)\n"
         "  --mute           mute audio\n"
         "  --no-audio       do not open an audio device\n"
         "  --fullscreen     start in fullscreen mode\n"
         "  --windowed       start in windowed mode\n"
         "  --level NAME     starting level (default: " TOD_START_LEVEL ")\n"
         "  --save PATH      quick-save target (default: " TOD_QUICKSAVE ")\n"
         "  --load PATH      load a save at playable startup\n"
         "  --skip-title     start directly in gameplay\n"
         "  --import-orig-save PATH  import original save and exit\n"
         "  --continue       resume " TOD_AUTOSAVE " beside the quicksave if present\n"
         "                   (an explicit --load takes precedence)\n"
         "  --smoke-play N   verify playable content with up to N combat ticks\n",
         tod_version(), argv0);
}

static void apply_settings(const tod_settings *s, launch_opts *opts, uint32_t *tick_hz)
{
  long v;
  tod_display_mode display;

  v = tod_settings_get_long(s, "video.width", TOD_DEFAULT_WIDTH);
  v = v < 320 ? 320 : (v > 4096 ? 4096 : v); /* clamp as long, then cast */
  opts->width = (int)v;
  v = tod_settings_get_long(s, "video.height", TOD_DEFAULT_HEIGHT);
  v = v < 240 ? 240 : (v > 4096 ? 4096 : v);
  opts->height = (int)v;
  v = tod_settings_get_long(s, "video.fullscreen", 0);
  opts->fullscreen = (v != 0);
  opts->fullscreen_exclusive = strcmp(tod_settings_get(s, "video.fullscreen_mode", "desktop"), "exclusive") == 0;
  opts->pause_unfocused = tod_settings_get_long(s, "window.pause_unfocused", 1) != 0;
  if (tod_display_mode_parse(tod_settings_get(s, "video.display", NULL), &display))
    opts->display = display;
  v = tod_settings_get_long(s, "video.scale", opts->scale);
  opts->scale = v < 1 ? 1 : (v > 8 ? 8 : (int)v);
  opts->vsync = tod_settings_get_long(s, "video.vsync", 1) != 0;
  v = tod_settings_get_long(s, "video.fps_cap", 0);
  opts->fps_cap = v < 0 ? 0 : v > 360 ? 360 : (int)v;
  opts->auto_loot = tod_settings_get_long(s, "game.auto_loot", 1) != 0;
  opts->bloom = tod_settings_get_long(s, "video.bloom", 1) != 0;
  opts->enhanced = tod_settings_get_long(s, "video.enhanced", 1) != 0;
  v = tod_settings_get_long(s, "audio.master", 80);
  opts->audio_master = v < 0 ? 0 : (v > 100 ? 100 : (int)v);
  v = tod_settings_get_long(s, "audio.music", 70);
  opts->audio_music = v < 0 ? 0 : (v > 100 ? 100 : (int)v);
  v = tod_settings_get_long(s, "audio.sfx", 90);
  opts->audio_sfx = v < 0 ? 0 : (v > 100 ? 100 : (int)v);
  opts->audio_mute = tod_settings_get_long(s, "audio.mute", 0) != 0;
  opts->audio_reverb = tod_audio_reverb_mode_parse(tod_settings_get(s, "audio.reverb", "auto"));
  const char *prompts = tod_settings_get(s, "ui.prompts", "auto");
  opts->prompts_mode = strcmp(prompts, "on") == 0 ? TOD_PROMPTS_ON
                       : strcmp(prompts, "off") == 0 ? TOD_PROMPTS_OFF : TOD_PROMPTS_AUTO;
  /* tick rate stays the provisional 30 Hz unless configured; the final
   * original rate is an RE question (P-01, OPEN-018) */
  v = tod_settings_get_long(s, "tick.hz", (long)TOD_TICK_HZ_PROVISIONAL);
  v = v < 1 ? 1 : (v > 1000 ? 1000 : v);
  *tick_hz = (uint32_t)v;
}

static bool settings_path_drive(const char *path)
{
#ifdef _WIN32
  return ((path[0] >= 'A' && path[0] <= 'Z') ||
          (path[0] >= 'a' && path[0] <= 'z')) && path[1] == ':';
#else
  (void)path;
  return false;
#endif
}

static bool settings_path_separator(char c)
{
#ifdef _WIN32
  return c == '/' || c == '\\';
#else
  return c == '/';
#endif
}

static const char *settings_path_value(const tod_settings *s, const char *settings_path,
                                       const char *key, char *out, size_t cap)
{
  const char *path = tod_settings_get(s, key, NULL);
  if (!path || !*path)
    return NULL;
  if (settings_path_separator(path[0]) || settings_path_drive(path))
    return path;

  size_t prefix = 0;
  bool drive = settings_path_drive(settings_path);
  if (!settings_path_separator(settings_path[0]) && !drive) {
    if (!getcwd(out, cap)) {
      tod_log(TOD_LOG_WARN, "settings: cannot resolve %s: %s", key, strerror(errno));
      return NULL;
    }
    prefix = strlen(out);
    if (!settings_path_separator(out[prefix - 1])) {
      if (prefix == cap - 1) {
        tod_log(TOD_LOG_WARN, "settings: resolved %s path is too long", key);
        return NULL;
      }
      out[prefix++] = '/';
    }
  }
  const char *slash = strrchr(settings_path, '/');
#ifdef _WIN32
  const char *backslash = strrchr(settings_path, '\\');
  if (!slash || (backslash && backslash > slash))
    slash = backslash;
#endif
  size_t dir_len = slash ? (size_t)(slash - settings_path) + 1 : (drive ? 2 : 0);
  size_t path_len = strlen(path) + 1;
  if (dir_len > cap - prefix || path_len > cap - prefix - dir_len) {
    tod_log(TOD_LOG_WARN, "settings: resolved %s path is too long", key);
    return NULL;
  }
  memcpy(out + prefix, settings_path, dir_len);
  memcpy(out + prefix + dir_len, path, path_len);
  return out;
}

static const char *apply_game_settings(const tod_settings *s, const char *settings_path,
                                       launch_opts *opts)
{
  static char game_dir[4096], mod_dir[4096], patch3[4096], profile_dir[4096];
  const char *difficulty = tod_settings_get(s, "game.difficulty", NULL);
  if (difficulty && !tod_difficulty_parse(difficulty, &opts->difficulty))
    tod_log(TOD_LOG_WARN, "settings: invalid game.difficulty '%s'; using base", difficulty);

  long coop = tod_settings_get_long(s, "game.coop", 1);
  opts->coop_players = coop < 1 ? 1 : (coop > 4 ? 4 : (int)coop);
  opts->endgame = tod_settings_get_long(s, "game.endgame", 0) == 1;
  opts->hardcore = tod_settings_get_long(s, "game.hardcore", 0) == 1;
  opts->mod_dir = settings_path_value(s, settings_path, "game.mod_dir", mod_dir, sizeof mod_dir);
  opts->patch3 = settings_path_value(s, settings_path, "game.patch3", patch3, sizeof patch3);
  opts->profile_dir = settings_path_value(s, settings_path, "game.profile_dir",
                                         profile_dir, sizeof profile_dir);
  opts->start_level = tod_settings_get(s, "game.start_level", NULL);
  return settings_path_value(s, settings_path, "game.dir", game_dir, sizeof game_dir);
}

static tod_rdrv parse_driver(const char *s)
{
  if (strcmp(s, "gles2") == 0)
    return TOD_RDRV_GLES2;
  if (strcmp(s, "software") == 0)
    return TOD_RDRV_SW;
  return TOD_RDRV_AUTO; /* GLES2 first, software fallback (L0-3) */
}

static tod_log_level parse_level(const char *s)
{
  if (strcmp(s, "debug") == 0) return TOD_LOG_DEBUG;
  if (strcmp(s, "info") == 0)  return TOD_LOG_INFO;
  if (strcmp(s, "warn") == 0)  return TOD_LOG_WARN;
  if (strcmp(s, "error") == 0) return TOD_LOG_ERROR;
  return TOD_LOG_INFO;
}

static int mount_gamedir(tod_vfs *vfs, const char *gamedir, const launch_opts *opts)
{
  static const char *const dirs[] = {"", "/LotFiles", "/app/LotFiles"};
  static const char *const lots[] = {"LoadSequence", "Config", "Base", "Characters",
                                    "Samurai", "Stream", "Quests", "World", "Patch2"};
  char path[4096];
  char verified_patch3[4096];
  const char *patch3 = opts->patch3;
  const char *expected_sha256 = NULL;
  if (!gamedir || !*gamedir || strlen(gamedir) >= sizeof path - 32)
    return -1;
  if (opts->difficulty != TOD_DIFF_BASE) {
    expected_sha256 = tod_difficulty_expected_sha256(opts->difficulty);
    if (!expected_sha256)
      return -1;
    if (!patch3 || !*patch3) {
      if (!opts->mod_dir || !*opts->mod_dir ||
          tod_mod_overlay_resolve_and_verify(opts->mod_dir, opts->difficulty,
                                            verified_patch3, sizeof verified_patch3, NULL)) {
        tod_log(TOD_LOG_ERROR, "could not verify Aklimovich %s overlay from --mod-dir",
                tod_difficulty_name(opts->difficulty));
        return -1;
      }
      patch3 = verified_patch3;
    }
  }
  for (size_t d = 0; d < sizeof dirs / sizeof dirs[0]; ++d) {
    tod_vfs *probe = NULL;
    snprintf(path, sizeof path, "%s%s/World.lot", gamedir, dirs[d]);
    if (tod_vfs_init(&probe) != TOD_VFS_OK)
      return -1;
    tod_vfs_status status = tod_vfs_mount_lot(probe, path, NULL);
    tod_vfs_shutdown(probe);
    if (status != TOD_VFS_OK)
      continue;
    for (size_t i = 0; i < sizeof lots / sizeof lots[0]; ++i) {
      snprintf(path, sizeof path, "%s%s/%s.lot", gamedir, dirs[d], lots[i]);
      {
        FILE *probe_fp = NULL;
        bool exists = tod_platform_open_regular_ro(path, &probe_fp, NULL) == TOD_PLATFORM_OPEN_OK;
        if (probe_fp)
          fclose(probe_fp);
        if (i != 1 && i != 7 && !exists)
          continue;
      }
      status = tod_vfs_mount_lot(vfs, path, NULL);
      if (status != TOD_VFS_OK) {
        tod_log(TOD_LOG_ERROR, "%s: %s", path, tod_vfs_status_str(status));
        return -1;
      }
    }
    if (patch3 && *patch3) {
      status = tod_vfs_mount_lot(vfs, patch3, expected_sha256);
      if (status != TOD_VFS_OK) {
        tod_log(TOD_LOG_ERROR, "%s: %s", patch3, tod_vfs_status_str(status));
        return -1;
      }
    }
    return 0;
  }
  return -1;
}

typedef struct {
  tod_vfs *vfs;
  tod_game *g;
  tod_audio_system audio;
  bool has_audio;
  char audio_music_level[64];
  tod_world_view *wv;
  tod_window win;
  tod_presenter pres;
  tod_canvas canvas;
  tod_endgame_profile profile;
  tod_platform_lock *profile_lock;
  const char *profile_dir;
  bool has_profile;
  bool fresh_clan_unsaved;
  uint32_t committed_codex;
} play_session;

static int read_optional_file(const char *path, size_t max_bytes, bool *out_exists,
                              uint8_t **out_buf, size_t *out_len)
{
  FILE *fp;
  uint64_t size;
  tod_platform_open_status status = tod_platform_open_regular_ro(path, &fp, &size);
  if (status != TOD_PLATFORM_OPEN_OK) {
    if (status == TOD_PLATFORM_OPEN_IO && errno == ENOENT) {
      *out_exists = false;
      *out_buf = NULL;
      *out_len = 0;
      return 0;
    }
    return -1;
  }
  if (size > max_bytes) {
    fclose(fp);
    return -1;
  }

  size_t len = (size_t)size;
  uint8_t *buf = malloc(len ? len : 1);
  bool read_ok = buf && fread(buf, 1, len, fp) == len && fgetc(fp) == EOF && !ferror(fp);
  if (fclose(fp) != 0 || !read_ok) {
    free(buf);
    return -1;
  }
  *out_exists = true;
  *out_buf = buf;
  *out_len = len;
  return 0;
}

static char *trim_setting(char *s)
{
  const char whitespace[] = " \t\r\n";
  s += strspn(s, whitespace);
  char *end = s + strlen(s);
  while (end > s && strchr(whitespace, end[-1]))
    *--end = '\0';
  return s;
}

static void persist_ini_setting(const char *path, const char *section,
                                const char *key, const char *value)
{
  uint8_t *buf = NULL;
  char *updated = NULL;
  char entry[64];
  char qualified[TOD_SETTINGS_KEY_MAX];
  bool exists;
  size_t len;
  int qualified_len = snprintf(qualified, sizeof qualified, "%s.%s", section, key);
  if (qualified_len < 0 || (size_t)qualified_len >= sizeof qualified)
    goto failed;
  if (read_optional_file(path, SIZE_MAX - sizeof entry, &exists, &buf, &len) != 0)
    goto failed;
  const char *text = exists ? (const char *)buf : "";
  const char *first_newline = memchr(text, '\n', len);
  const char *newline = first_newline && first_newline > text && first_newline[-1] == '\r'
                        ? "\r\n" : "\n";
  size_t start = 0, end = 0, section_end = len;
  bool found_section = false, in_section = false, at_root = true;
  bool replace = false, replace_root = false;
  for (size_t pos = 0; pos < len;) {
    const char *lf = memchr(text + pos, '\n', len - pos);
    size_t next = lf ? (size_t)(lf - text) + 1 : len;
    size_t count = next - pos;
    char line[512]; /* Match tod_settings_load's physical line limit. */
    if (count < sizeof line && (lf || count + 1 < sizeof line)) {
      memcpy(line, text + pos, count);
      line[count] = '\0';
      char *s = trim_setting(line);
      if (*s == '[') {
        char *close = strchr(s, ']');
        if (close && (size_t)(close - s - 1) < TOD_SETTINGS_KEY_MAX) {
          if (in_section)
            section_end = pos;
          *close = '\0';
          const char *name = trim_setting(s + 1);
          at_root = *name == '\0';
          in_section = strcmp(name, section) == 0;
          found_section |= in_section;
        }
      } else if ((in_section || at_root) && *s && *s != ';' && *s != '#') {
        char *eq = strchr(s, '=');
        if (eq) {
          *eq = '\0';
          if (strcmp(trim_setting(s), at_root ? qualified : key) == 0) {
            replace = true; /* The last assignment wins. */
            replace_root = at_root;
            start = pos;
            end = lf ? next - 1 : next;
            if (end > start && text[end - 1] == '\r')
              --end;
          }
        }
      }
    }
    pos = next;
  }
  if (!replace)
    start = end = in_section ? len : section_end;
  bool add_section = !replace && !found_section;
  int count = snprintf(entry, sizeof entry, "%s%s%s%s%s%s=%s%s",
                       !replace && start && text[start - 1] != '\n' ? newline : "",
                       add_section ? "[" : "", add_section ? section : "",
                       add_section ? "]" : "", add_section ? newline : "",
                       replace_root ? qualified : key, value, replace ? "" : newline);
  if (count < 0 || (size_t)count >= sizeof entry)
    goto failed;
  size_t entry_len = (size_t)count;
  size_t updated_len = len - (end - start) + entry_len;
  updated = malloc(updated_len);
  if (!updated)
    goto failed;
  memcpy(updated, text, start);
  memcpy(updated + start, entry, entry_len);
  memcpy(updated + start + entry_len, text + end, len - end);
  if (tod_platform_write_atomic(path, updated, updated_len) == 0)
    goto done;

failed:
  tod_log(TOD_LOG_DEBUG, "settings: could not persist %s.%s in %s", section, key, path);
done:
  free(updated);
  free(buf);
}

static int commit_profile(play_session *p)
{
  if (tod_endgame_profile_commit(p->profile_dir, p->profile.hardcore, &p->profile)) {
    tod_log(TOD_LOG_ERROR, "could not commit endgame profile in %s", p->profile_dir);
    return -1;
  }
  p->committed_codex = p->profile.codex_discovered;
  return 0;
}

static int recover_pending_clan(play_session *p)
{
  tod_endgame_clan_tx *tx = &p->profile.pending_clan;
  if (!tx->active)
    return 0;

  bool exists;
  uint8_t *buf;
  size_t len;
  if (read_optional_file(tx->save_path, TOD_GAME_SAVE_MAX_BYTES, &exists, &buf, &len) != 0) {
    tod_log(TOD_LOG_ERROR, "Could not read save while recovering pending clan: %s", tx->save_path);
    return -1;
  }
  if (exists) {
    bool is_eg;
    uint64_t pid, cid, cnonce;
    int peek = tod_game_save_peek_identity(buf, len, &is_eg, &pid, &cid, &cnonce);
    free(buf);
    if (peek != 0) {
      tod_log(TOD_LOG_ERROR, "Corrupt save file while recovering pending clan");
      return -1;
    }
    if (is_eg && pid == p->profile.profile_id && cid == tx->clan_id && cnonce == tx->clan_nonce) {
      *tx = (tod_endgame_clan_tx){0};
      return commit_profile(p);
    }
  }

  tod_endgame_profile_release_clan_id(&p->profile, tx->clan_id);
  p->profile.codex_discovered = tx->prev_codex;
  *tx = (tod_endgame_clan_tx){0};
  return commit_profile(p);
}

static int init_endgame_profile(play_session *p, const launch_opts *opts,
                                bool resuming_save, uint64_t *out_clan_id)
{
  if (opts->hardcore && (!opts->profile_dir || !*opts->profile_dir)) {
    tod_log(TOD_LOG_ERROR, "hardcore requires --profile-dir or game.profile_dir for the Fallen Ledger");
    return -1;
  }
  if (!p->has_profile && opts->profile_dir && *opts->profile_dir) {
    if (tod_endgame_profile_open_and_load(opts->profile_dir, opts->hardcore,
                                          &p->profile, &p->profile_lock)) {
      tod_log(TOD_LOG_ERROR, "could not initialize endgame profile in %s", opts->profile_dir);
      return -1;
    }
    p->profile_dir = opts->profile_dir;
    if (recover_pending_clan(p) != 0) {
      tod_platform_lock_release(p->profile_lock);
      p->profile_lock = NULL;
      return -1;
    }
    p->has_profile = true;
    p->committed_codex = p->profile.codex_discovered;
  }
  *out_clan_id = 1;
  if (p->has_profile) {
    if (resuming_save) {
      *out_clan_id = 0;
      p->fresh_clan_unsaved = false;
    } else {
      if (tod_endgame_profile_alloc_clan_id(&p->profile, out_clan_id)) return -1;
      p->fresh_clan_unsaved = true;
    }
  }
  return 0;
}

static int play_init(play_session *p, const char *gamedir, const launch_opts *opts,
                     unsigned long long seed, tod_rdrv driver, bool resuming_save)
{
  int w = opts->width, h = opts->height;
  const char *level = opts->start_level ? opts->start_level : TOD_START_LEVEL;
  if (tod_vfs_init(&p->vfs) != TOD_VFS_OK || mount_gamedir(p->vfs, gamedir, opts))
    return -1;
  p->g = calloc(1, sizeof *p->g);
  if (!p->g || tod_game_init_vfs(p->g, p->vfs, level, seed, w, h))
    return -1;
  if (opts->endgame) {
    uint64_t clan_id;
    if (init_endgame_profile(p, opts, resuming_save, &clan_id) != 0) return -1;
    tod_game_enable_endgame(p->g, opts->difficulty, opts->hardcore, opts->endgame_seed,
                            opts->start_depth, p->has_profile ? &p->profile : NULL, clan_id);
  }
  if (opts->coop_players > 1)
    tod_game_set_coop_players(p->g, (uint8_t)opts->coop_players);
  if (tod_window_init(&p->win, w * opts->scale, h * opts->scale, opts->fullscreen))
    return -1;
  tod_window_set_fullscreen_mode(&p->win, opts->fullscreen_exclusive);
  if (opts->fullscreen) tod_window_set_fullscreen(&p->win, true);
  if (tod_presenter_init(&p->pres, &p->win, driver)) return -1;
  tod_presenter_set_canvas(&p->pres, w, h);
  tod_presenter_set_display(&p->pres, opts->display);
  tod_presenter_set_bloom(&p->pres, opts->enhanced ? opts->bloom : false);
  tod_game_set_canvas_size(p->g, w, h);
  if (tod_canvas_init(&p->canvas, w, h))
    return -1;
  p->wv = calloc(1, sizeof *p->wv);
  if (!p->wv || tod_world_view_init(p->wv, p->vfs)) return -1;
  tod_world_view_set_classic(p->wv, !opts->enhanced);
  return 0;
}

static int play_shutdown(play_session *p)
{
  int rc = 0;
  if (p->has_audio) {
    tod_audio_shutdown(&p->audio);
    p->has_audio = false;
  }
  if (p->has_profile && p->profile_dir && *p->profile_dir) {
    if (p->fresh_clan_unsaved && (!p->g || !p->g->hardcore_dead)) {
      tod_endgame_profile_release_clan_id(&p->profile, p->g ? p->g->clan_id : 0);
      p->fresh_clan_unsaved = false;
    }
    if (p->profile.codex_discovered != p->committed_codex && commit_profile(p) != 0)
      rc = -1;
  }
  if (p->profile_lock)
    tod_platform_lock_release(p->profile_lock);
  tod_world_view_shutdown(p->wv);
  free(p->wv);
  tod_canvas_free(&p->canvas);
  tod_presenter_shutdown(&p->pres);
  if (p->win.window)
    tod_window_shutdown(&p->win);
  tod_game_shutdown(p->g);
  free(p->g);
  tod_vfs_shutdown(p->vfs);
  tod_endgame_profile_shutdown(&p->profile);
  memset(p, 0, sizeof *p);
  return rc;
}

static int save_game(tod_game *g, const char *path, bool load)
{
  uint8_t *buf = NULL;
  size_t len;
  int rc = load ? tod_platform_read_file(path, TOD_GAME_SAVE_MAX_BYTES, &buf, &len)
                : tod_game_save_encode(g, &buf, &len);
  if (!rc)
    rc = load ? tod_game_save_decode(g, buf, len) : tod_platform_write_atomic(path, buf, len);
  free(buf);
  if (rc)
    tod_log(TOD_LOG_ERROR, "%s failed: %s", load ? "load" : "save", path);
  return rc;
}

typedef struct {
  SDL_Thread *thread;
  SDL_mutex *lock;
  SDL_cond *cond;
  bool stop, has_pending, writing;
  char path[4096];
  uint8_t *buf;
  size_t len;
} async_saver;

static int async_saver_worker(void *arg)
{
  async_saver *s = arg;
  SDL_LockMutex(s->lock);
  for (;;) {
    while (!s->has_pending && !s->stop) SDL_CondWait(s->cond, s->lock);
    if (s->stop) break;
    char path[sizeof s->path];
    memcpy(path, s->path, sizeof path);
    uint8_t *buf = s->buf;
    size_t len = s->len;
    s->buf = NULL; s->has_pending = false; s->writing = true;
    SDL_UnlockMutex(s->lock);
    if (tod_platform_write_atomic(path, buf, len) != 0)
      tod_log(TOD_LOG_ERROR, "autosave failed: %s", path);
    free(buf);
    SDL_LockMutex(s->lock);
    s->writing = false;
    SDL_CondBroadcast(s->cond);
  }
  SDL_UnlockMutex(s->lock);
  return 0;
}

static bool async_saver_init(async_saver *s)
{
  s->lock = SDL_CreateMutex();
  s->cond = SDL_CreateCond();
  if (s->lock && s->cond) s->thread = SDL_CreateThread(async_saver_worker, "autosave", s);
  if (s->thread) return true;
  if (s->cond) SDL_DestroyCond(s->cond);
  if (s->lock) SDL_DestroyMutex(s->lock);
  memset(s, 0, sizeof *s);
  return false;
}

static void async_saver_enqueue(async_saver *s, const char *path, uint8_t *buf, size_t len)
{
  SDL_LockMutex(s->lock);
  free(s->buf);
  snprintf(s->path, sizeof s->path, "%s", path);
  s->buf = buf; s->len = len; s->has_pending = true;
  SDL_CondSignal(s->cond);
  SDL_UnlockMutex(s->lock);
}

static void async_saver_flush(async_saver *s)
{
  if (!s->thread) return;
  SDL_LockMutex(s->lock);
  while (s->has_pending || s->writing) SDL_CondWait(s->cond, s->lock);
  SDL_UnlockMutex(s->lock);
}

static void async_saver_shutdown(async_saver *s)
{
  if (!s->thread) return;
  async_saver_flush(s);
  SDL_LockMutex(s->lock);
  s->stop = true;
  SDL_CondSignal(s->cond);
  SDL_UnlockMutex(s->lock);
  SDL_WaitThread(s->thread, NULL);
  SDL_DestroyCond(s->cond);
  SDL_DestroyMutex(s->lock);
}

static int save_checkpoint(play_session *p, const char *quick, bool *quick_saved)
{
  if (!p->has_profile || !p->fresh_clan_unsaved) {
    if (p->has_profile && p->profile_dir &&
        p->profile.codex_discovered != p->committed_codex && commit_profile(p) != 0) {
      tod_game_push_msg(p->g, "Save failed: profile error");
      return -1;
    }
    if (save_game(p->g, quick, false) != 0) {
      tod_game_push_msg(p->g, "Save failed");
      return -1;
    }
    *quick_saved = true;
    return 0;
  }

  if (!quick || !*quick || strlen(quick) >= TOD_ENDGAME_SAVE_PATH_CAP) {
    tod_game_push_msg(p->g, "Save path too long");
    return -1;
  }
  bool exists = false;
  uint8_t *old_buf = NULL;
  size_t old_len = 0;
  if (read_optional_file(quick, TOD_GAME_SAVE_MAX_BYTES, &exists, &old_buf, &old_len) != 0) {
    free(old_buf);
    tod_game_push_msg(p->g, "Save failed: existing save unreadable");
    return -1;
  }
  free(old_buf);

  tod_endgame_clan_tx *tx = &p->profile.pending_clan;
  *tx = (tod_endgame_clan_tx){
    .active = true,
    .clan_id = p->g->clan_id,
    .clan_nonce = p->g->clan_nonce,
    .prev_codex = p->committed_codex,
  };
  snprintf(tx->save_path, sizeof tx->save_path, "%s", quick);
  if (commit_profile(p) != 0) {
    *tx = (tod_endgame_clan_tx){0};
    tod_game_push_msg(p->g, "Save failed: profile error");
    return -1;
  }
  if (save_game(p->g, quick, false) != 0) {
    *tx = (tod_endgame_clan_tx){0};
    tod_endgame_profile_release_clan_id(&p->profile, p->g->clan_id);
    if (commit_profile(p) != 0)
      return -2;
    if (tod_endgame_profile_restore_clan(&p->profile, p->g->clan_id, p->g->clan_nonce) != 0) {
      tod_log(TOD_LOG_ERROR, "Fatal: could not restore clan reservation after save failure");
      return -2;
    }
    tod_game_push_msg(p->g, "Save failed");
    return -1;
  }
  *tx = (tod_endgame_clan_tx){0};
  if (commit_profile(p) != 0) {
    tod_log(TOD_LOG_ERROR, "Fatal: could not finalize pending clan checkpoint");
    return -2;
  }

  p->fresh_clan_unsaved = false;
  *quick_saved = true;
  return 0;
}

static int reload_checkpoint(play_session *p, const char *path)
{
  tod_game *g = p->g;
  bool released_fresh = p->has_profile && p->fresh_clan_unsaved;
  uint64_t fresh_id = g->clan_id, fresh_nonce = g->clan_nonce;
  if (released_fresh)
    tod_endgame_profile_release_clan_id(&p->profile, fresh_id);
  if (save_game(g, path, true) != 0) {
    if (released_fresh &&
        tod_endgame_profile_restore_clan(&p->profile, fresh_id, fresh_nonce) != 0) {
      tod_log(TOD_LOG_ERROR, "Fatal: could not restore Hardcore clan reservation");
      return -2;
    }
    return -1;
  }
  p->fresh_clan_unsaved = false;
  if (p->has_profile && p->profile_dir && g->profile_needs_commit) {
    if (commit_profile(p) != 0) {
      tod_log(TOD_LOG_ERROR, "Fatal: could not persist vault crash recovery");
      return -2;
    }
    g->profile_needs_commit = false;
  }
  tod_game_set_canvas_size(g, p->canvas.w, p->canvas.h);
  return 0;
}

static int persist_vault_transfer(play_session *p, const char *quick,
                                  const tod_game_item prev_inv[TOD_GAME_INV_MAX],
                                  uint64_t prev_vseq)
{
  if (commit_profile(p) != 0) {
    (void)tod_endgame_profile_abort_vault_tx(&p->profile);
    memcpy(p->g->inv, prev_inv, sizeof prev_inv[0] * TOD_GAME_INV_MAX);
    p->g->vault_seq = prev_vseq;
    tod_game_push_msg(p->g, "Vault transfer failed: profile error");
    return -1;
  }

  if (save_game(p->g, quick, false) != 0) {
    (void)tod_endgame_profile_abort_vault_tx(&p->profile);
    memcpy(p->g->inv, prev_inv, sizeof prev_inv[0] * TOD_GAME_INV_MAX);
    p->g->vault_seq = prev_vseq;
    if (commit_profile(p) != 0)
      return -2;
    tod_game_push_msg(p->g, "Vault transfer failed: save error");
    return -1;
  }
  tod_endgame_profile_finish_vault_tx(&p->profile);
  if (commit_profile(p) != 0)
    return -2;
  return 0;
}

static int save_game_reserved(tod_game *g, tod_platform_reserved_file *rf, bool load)
{
  uint8_t *buf = NULL;
  size_t len;
  int rc = load ? tod_platform_reserved_read(rf, TOD_GAME_SAVE_MAX_BYTES, &buf, &len)
                : tod_game_save_encode(g, &buf, &len);
  if (!rc)
    rc = load ? tod_game_save_decode(g, buf, len) : tod_platform_reserved_write(rf, buf, len);
  free(buf);
  if (rc)
    tod_log(TOD_LOG_ERROR, "%s failed: %s", load ? "load" : "save", tod_platform_reserved_path(rf));
  return rc;
}

static const tod_game_cmd idle = {.select_hero = -1, .equip_inv_idx = -1, .teleport_gate_idx = -1};

static int8_t gate_index(const tod_game *g, const char *level)
{
  for (size_t i = 0; i < g->gate_count; ++i)
    if (!strcmp(g->gates[i].level_name, level))
      return (int8_t)i;
  return -1;
}

static size_t smoke_pixels(play_session *p)
{
  tod_canvas *c = &p->canvas;
  tod_world_view_render(p->wv, c, p->g);
  if (tod_presenter_draw_rgba(&p->pres, c->rgba, c->w, c->h, c->stride) ||
      tod_presenter_readback(&p->pres, c->rgba, c->stride))
    return 0;
  size_t count = 0;
  for (int y = 0; y < c->h; ++y)
    for (int x = 0; x < c->w; ++x) {
      const uint8_t *pixel = c->rgba + (size_t)y * c->stride + (size_t)x * 4;
      count += pixel[0] != 14 || pixel[1] != 16 || pixel[2] != 22;
    }
  return count;
}

static int32_t px(int64_t fixed)
{
  return (int32_t)(fixed / 65536 - (fixed % 65536 < 0));
}

static int run_smoke_play(const char *gamedir, const launch_opts *opts, unsigned long long seed,
                          tod_rdrv rdrv, long n_ticks)
{
  play_session p = {0};
  tod_game *g2 = NULL;
  int rc = 1;
  size_t pixels = 0;
  unsigned long long digest = 0;
  char save_display[512];
  tod_platform_reserved_file *rf =
      tod_platform_reserve_temp((const char *[]){getenv("TMPDIR"), "."},
                                  2, "tod_smoke");
  if (!rf) {
    tod_log(TOD_LOG_ERROR, "smoke-play: could not reserve a temporary save");
    goto done;
  }
  const char *rf_path = tod_platform_reserved_path(rf);
  snprintf(save_display, sizeof save_display, "%s", rf_path);
  if (play_init(&p, gamedir, opts, seed, rdrv, false)) {
    tod_log(TOD_LOG_ERROR, "smoke-play: initialization failed before frame0");
    goto done;
  }
  pixels = smoke_pixels(&p);
  if (pixels < 50000) {
    tod_log(TOD_LOG_ERROR, "smoke-play: frame0 pixels=%zu, expected at least 50000", pixels);
    goto done;
  }
  tod_game *g = p.g;
  int64_t x0 = g->party[0].x;
  tod_game_cmd cmd = idle;
  for (int i = 0; i < 20; ++i) {
    cmd.select_hero = (int8_t)(i / 5);
    cmd.move_dx = 1;
    tod_game_tick(g, &cmd);
  }
  if (g->party[0].x == x0) {
    tod_log(TOD_LOG_ERROR, "smoke-play: hero move failed, hero 0 x did not change");
    goto done;
  }
  cmd = idle;
  cmd.teleport_gate_idx = gate_index(g, "Citadel1_Outside");
  if (cmd.teleport_gate_idx < 0) {
    tod_log(TOD_LOG_ERROR, "smoke-play: Citadel1_Outside transition gate missing");
    goto done;
  }
  tod_game_tick(g, &cmd);
  pixels = smoke_pixels(&p);
  if (!g->transitions || pixels < 50000) {
    tod_log(TOD_LOG_ERROR, "smoke-play: Citadel1_Outside transition failed, transitions=%u pixels=%zu",
            g->transitions, pixels);
    goto done;
  }
  bool cave_attempted = false;
  const long cave_tick = n_ticks / 2;
  for (long i = 0; i < n_ticks; ++i) {
    cmd = idle;
    cmd.select_hero = i >= n_ticks / 3 ? 2 : 0;
    const tod_game_hero *hero = &g->party[(int)cmd.select_hero];
    if (!hero->alive)
      hero = &g->party[g->active_hero];
    bool found_hostile = false;
    uint64_t best = 0;
    int32_t target_x = 0, target_y = 0;
    for (size_t j = 0; j < g->actor_count; ++j) {
      const tod_game_actor *a = &g->actors[j];
      if (!a->active || !a->alive || !a->hostile)
        continue;
      uint64_t dx = (int64_t)px(a->x) - px(hero->x);
      uint64_t dy = (int64_t)px(a->y) - px(hero->y);
      uint64_t dx_sq = dx * dx, dy_sq = dy * dy;
      uint64_t distance = dx_sq > UINT64_MAX - dy_sq ? UINT64_MAX : dx_sq + dy_sq;
      if (!found_hostile || distance < best) {
        best = distance;
        found_hostile = true;
        target_x = px(a->x);
        target_y = px(a->y);
      }
    }
    if (!cave_attempted && ((!g->kills && i == cave_tick) || !found_hostile)) {
      cmd.teleport_gate_idx = gate_index(g, "CaveMud1");
      if (cmd.teleport_gate_idx < 0) {
        tod_log(TOD_LOG_ERROR, "smoke-play: CaveMud1 combat fallback gate missing");
        goto done;
      }
      cave_attempted = true;
    }
    if (cmd.teleport_gate_idx < 0) {
      cmd.click_world = found_hostile && (hero->target_actor < 0 || i % 16 == 0);
      cmd.click_world_x = target_x;
      cmd.click_world_y = target_y;
      /* Out-of-range melee swings interrupt pursuit. */
      cmd.attack_pressed = cmd.click_world && (hero->is_ranged ||
                           best <= (uint64_t)hero->range_px * hero->range_px);
    }
    cmd.pickup_pressed = true;
    tod_game_tick(g, &cmd);
  }
  if (!g->kills) {
    tod_log(TOD_LOG_ERROR, "smoke-play: combat kills=0 after %ld ticks", n_ticks);
    goto done;
  }
  cmd = idle;
  cmd.select_hero = 2;
  cmd.attack_pressed = cmd.pickup_pressed = cmd.use_hp_potion = true;
  cmd.equip_inv_idx = 0;
  for (int i = 0; i < 10; ++i)
    tod_game_tick(g, &cmd);
  digest = (unsigned long long)tod_game_digest(g);
  g2 = calloc(1, sizeof *g2);
  if (!g2 || tod_game_init_vfs(g2, p.vfs, TOD_START_LEVEL, 99, p.canvas.w, p.canvas.h)) {
    tod_log(TOD_LOG_ERROR, "smoke-play: save/reload game initialization failed");
    goto done;
  }
  if (save_game_reserved(g, rf, false)) {
    tod_log(TOD_LOG_ERROR, "smoke-play: save/reload could not save %s", save_display);
    goto done;
  }
  if (opts->endgame)
    tod_game_enable_endgame(g2, g->difficulty, g->hardcore_enabled, g->world_seed,
                            g->dungeon_depth, p.has_profile ? &p.profile : NULL, g->clan_id);
  if (opts->coop_players > 1)
    tod_game_set_coop_players(g2, (uint8_t)opts->coop_players);
  if (save_game_reserved(g2, rf, true)) {
    tod_log(TOD_LOG_ERROR, "smoke-play: save/reload load failed for %s", save_display);
    goto done;
  }
  unsigned long long loaded_digest = (unsigned long long)tod_game_digest(g2);
  if (loaded_digest != digest) {
    tod_log(TOD_LOG_ERROR, "smoke-play: save/reload digest mismatch, expected=0x%016llx actual=0x%016llx",
            digest, loaded_digest);
    goto done;
  }
  rc = 0;
done:
  if (rf && tod_platform_reserved_cleanup(rf)) {
    tod_log(TOD_LOG_ERROR, "smoke-play: save/reload cleanup failed for %s", save_display);
    rc = 1;
  }
  if (rc)
    tod_log(TOD_LOG_ERROR, "smoke-play failed");
  else
    printf("smoke-play: pixels=%zu cache_kib=%zu transitions=%u kills=%u digest=0x%016llx PASS\n",
           pixels, tod_world_view_cache_bytes(p.wv) / 1024, p.g->transitions, p.g->kills, digest);
  tod_game_shutdown(g2);
  free(g2);
  if (play_shutdown(&p) != 0) rc = 1;
  return rc;
}

static void close_modals(tod_world_view *wv)
{
  wv->show_help = wv->show_inv = wv->show_portals = false;
  wv->show_stash = wv->show_cube = wv->show_codex = wv->show_quests = false;
  wv->show_stats = wv->show_options = wv->show_spells = wv->show_tactics = false;
  wv->show_service = 0;
  wv->portal_page = 0;
}

static void toggle_modal(tod_world_view *wv, bool *field)
{
  bool show = !*field;
  close_modals(wv);
  *field = show;
}

static void toggle_side_modal(tod_world_view *wv, bool *field)
{
  bool show = !*field;
  wv->show_help = wv->show_portals = wv->show_options = false;
  wv->show_stash = wv->show_cube = wv->show_codex = wv->show_quests = wv->show_spells = wv->show_tactics = false;
  wv->show_service = 0;
  wv->portal_page = 0;
  *field = show;
}

static bool modal_open(const tod_world_view *wv)
{
  return wv->show_help || wv->show_inv || wv->show_portals ||
         wv->show_stash || wv->show_cube || wv->show_codex || wv->show_quests || wv->show_stats ||
         wv->show_options || wv->show_spells || wv->show_tactics || wv->show_service != 0;
}

static void toggle_service(tod_world_view *wv, tod_audio_system *audio, tod_game *g, uint8_t service)
{
  static const char *const vocals[] = {
    "", "Quests/Vocals/Interface Tutorials/TB/TB_1_Daimyo.wav",
    "Quests/Vocals/Interface Tutorials/TB/TB_INTRO_Blacksmith.wav",
    "Quests/Vocals/Interface Tutorials/TP/TP_1_Priest.wav"
  };
  bool show = wv->show_service != service;
  if (show && !tod_services_can_access(g, service == 1 ? TOD_SVC_SWAP_RESERVE :
                                       service == 2 ? TOD_SVC_SMITH_REPAIR_ALL : TOD_SVC_PRIEST_HEAL_PARTY)) {
    tod_game_push_msg(g, "Shrine services unavailable in combat or dungeons");
    return;
  }
  close_modals(wv);
  if (show) {
    wv->show_service = service;
    wv->service_cursor = 0;
    tod_audio_play_vfs(audio, vocals[service], 85, 0);
  }
}

static const char *save_basename(const char *path)
{
  const char *basename = path + (settings_path_drive(path) ? 2 : 0);
  for (const char *s = basename; *s; ++s)
    if (settings_path_separator(*s))
      basename = s + 1;
  return basename;
}

static bool save_slot_path(const char *quick, int slot_1_to_5, char *out, size_t cap)
{
  if (slot_1_to_5 < 1 || slot_1_to_5 > TOD_WV_SAVE_SLOTS)
    return false;
  size_t dir_len = (size_t)(save_basename(quick) - quick);
  if (dir_len > cap || cap - dir_len < sizeof (TOD_SLOT_PREFIX "1" TOD_SAVE_EXT))
    return false;
  memcpy(out, quick, dir_len);
  snprintf(out + dir_len, cap - dir_len, TOD_SLOT_PREFIX "%d" TOD_SAVE_EXT, slot_1_to_5);
  return true;
}

static bool options_slots_locked(const tod_game *g)
{
  return g->hardcore_dead || (g->endgame_enabled && g->hardcore_enabled);
}

static void refresh_options_state(play_session *p, const launch_opts *opts, const char *quick)
{
  tod_wv_options_state *state = &p->wv->opt_state;
  state->display_mode = tod_presenter_display(&p->pres);
  state->fullscreen = tod_window_is_fullscreen(&p->win);
  state->vsync = opts->vsync;
  state->master_vol = opts->audio_master;
  state->music_vol = opts->audio_music;
  state->sfx_vol = opts->audio_sfx;
  state->muted = opts->audio_mute;
  state->reverb_mode = opts->audio_reverb;
  state->prompts_mode = opts->prompts_mode;
  state->auto_loot = opts->auto_loot;
  state->hardcore_locked = options_slots_locked(p->g);
  for (int i = 0; i < TOD_WV_SAVE_SLOTS; ++i) {
    char path[4096];
    struct stat st;
    tod_wv_save_slot_info *slot = &state->slots[i];
    slot->occupied = save_slot_path(quick, i + 1, path, sizeof path) && stat(path, &st) == 0 &&
#ifdef _WIN32
                     (st.st_mode & _S_IFMT) == _S_IFREG;
#else
                     S_ISREG(st.st_mode);
#endif
    if (slot->occupied) {
      uint8_t *sbuf = NULL; size_t slen = 0;
      char level[64]; int hero_level; uint64_t gold;
      if (tod_platform_read_file(path, 8u * 1024u * 1024u, &sbuf, &slen) == 0 &&
          tod_game_save_peek_summary(sbuf, slen, level, sizeof level, &hero_level, &gold) == 0) {
        char *base = level;
        for (char *q = level; *q; ++q) if (*q == '/' || *q == '\\') base = q + 1;
        char *ext = strrchr(base, '.');
        if (ext && strcmp(ext, ".lvl") == 0) *ext = '\0';
        snprintf(slot->summary, sizeof slot->summary, "Lv%d %.18s (%lluK)", hero_level, base,
                 (unsigned long long)(gold / 1000));
      } else {
        snprintf(slot->summary, sizeof slot->summary, "Saved (%llu KiB)", (unsigned long long)st.st_size / 1024);
      }
      free(sbuf);
    } else
      snprintf(slot->summary, sizeof slot->summary, "Empty");
  }
}

static void adjust_option(play_session *p, launch_opts *opts, const char *settings_path,
                          int row, int step)
{
  static const char *const prompts[] = {"auto", "on", "off"};
  const char *section = "video";
  const char *key, *value;
  char number[4];
  switch (row) {
  case TOD_OPT_DISPLAY:
    /* Enum order wraps from CRT to sharp, then linear and sharp2x. */
    opts->display = (tod_presenter_display(&p->pres) + step + TOD_DISP_COUNT) % TOD_DISP_COUNT;
    tod_presenter_set_display(&p->pres, opts->display);
    key = "display";
    value = tod_display_mode_name(opts->display);
    break;
  case TOD_OPT_FULLSCREEN:
    tod_window_set_fullscreen(&p->win, !tod_window_is_fullscreen(&p->win));
    opts->fullscreen = tod_window_is_fullscreen(&p->win);
    key = "fullscreen";
    value = opts->fullscreen ? "1" : "0";
    break;
  case TOD_OPT_VSYNC: {
    opts->vsync = !opts->vsync;
    bool live = tod_presenter_set_vsync(&p->pres, opts->vsync);
    key = "vsync";
    value = opts->vsync ? "1" : "0";
    tod_game_push_msg(p->g, live ? (opts->vsync ? "VSync: On" : "VSync: Off")
                                 : "VSync saved (applies on restart)");
    break;
  }
  case TOD_OPT_MASTER:
  case TOD_OPT_MUSIC:
  case TOD_OPT_SFX: {
    int *volume[] = {&opts->audio_master, &opts->audio_music, &opts->audio_sfx};
    const char *const keys[] = {"master", "music", "sfx"};
    int *v = volume[row - TOD_OPT_MASTER];
    int next = *v + step * 10;
    *v = next < 0 ? 0 : next > 100 ? 100 : next;
    snprintf(number, sizeof number, "%d", *v);
    section = "audio";
    key = keys[row - TOD_OPT_MASTER];
    value = number;
    break;
  }
  case TOD_OPT_MUTE:
    opts->audio_mute = !opts->audio_mute;
    section = "audio";
    key = "mute";
    value = opts->audio_mute ? "1" : "0";
    break;
  case TOD_OPT_REVERB:
    opts->audio_reverb = (opts->audio_reverb + step + TOD_AUDIO_REVERB_MODE_COUNT) % TOD_AUDIO_REVERB_MODE_COUNT;
    section = "audio";
    key = "reverb";
    value = tod_audio_reverb_mode_name(opts->audio_reverb);
    tod_audio_apply_level_reverb(&p->audio, p->wv && p->wv->show_title ? TOD_START_LEVEL : p->g->level_name,
                                 opts->audio_reverb);
    break;
  case TOD_OPT_PROMPTS:
    opts->prompts_mode = (opts->prompts_mode + step + 3) % 3;
    section = "ui";
    key = "prompts";
    value = prompts[opts->prompts_mode];
    break;
  case TOD_OPT_AUTOLOOT:
    opts->auto_loot = !opts->auto_loot;
    section = "game";
    key = "auto_loot";
    value = opts->auto_loot ? "1" : "0";
    break;
  default:
    return;
  }
  if (row >= TOD_OPT_MASTER && row <= TOD_OPT_MUTE)
    tod_audio_set_volumes(&p->audio, opts->audio_master, opts->audio_music,
                          opts->audio_sfx, opts->audio_mute);
  persist_ini_setting(settings_path, section, key, value);
}

static bool save_screenshot(const tod_canvas *canvas)
{
  char prefix[48];
  char path[64];
  time_t now = time(NULL);
  if (now == (time_t)-1)
    return false;
  const struct tm *stamp = localtime(&now);
  if (!stamp ||
      !strftime(prefix, sizeof prefix, "Screenshots/todport-%Y%m%d-%H%M%S", stamp))
    return false;
#ifdef _WIN32
  if (_mkdir("Screenshots") != 0 && errno != EEXIST)
#else
  if (mkdir("Screenshots", 0755) != 0 && errno != EEXIST)
#endif
    return false;
  for (int n = 0; n < 1000; ++n) {
    snprintf(path, sizeof path, "%s-%03d.png", prefix, n);
    if (tod_presenter_save_png(canvas->rgba, canvas->w, canvas->h, canvas->stride, path) == 0)
      return true;
    if (errno != EEXIST)
      return false;
  }
  return false;
}

static void leave_title(play_session *p, tod_world_view *wv, const tod_game *g, const tod_canvas *c,
                        const launch_opts *opts)
{
  wv->show_title = false;
  wv->movie_title[0] = '\0';
  snprintf(p->audio_music_level, sizeof p->audio_music_level, "%s", g->level_name);
  tod_audio_play_level_music(&p->audio, &g->world_ini, g->level_name);
  tod_audio_apply_level_reverb(&p->audio, g->level_name, opts->audio_reverb);
  tod_window_set_cursor_visible(!(wv->ui.loaded && wv->ui.cursor_game.rgba &&
                                  c->w >= 800 && c->h >= 600));
}

static bool title_change_difficulty(play_session *p, const char *gamedir,
                                    launch_opts *opts, tod_difficulty difficulty,
                                    unsigned long long seed)
{
  if (difficulty == opts->difficulty) return true;
  launch_opts next = *opts;
  next.difficulty = difficulty;
  tod_vfs *vfs = NULL;
  tod_game *game = NULL;
  if (tod_vfs_init(&vfs) != TOD_VFS_OK || mount_gamedir(vfs, gamedir, &next)) goto fail;
  game = calloc(1, sizeof *game);
  if (!game || tod_game_init_vfs(game, vfs, next.start_level ? next.start_level : TOD_START_LEVEL,
                                  seed, p->canvas.w, p->canvas.h)) goto fail;
  game->hardcore_enabled = opts->hardcore;
  game->endgame_enabled = p->g->endgame_enabled;
  game->profile = p->g->profile;
  game->clan_id = p->g->clan_id;
  game->clan_nonce = p->g->clan_nonce;
  game->difficulty = difficulty;
  if (opts->endgame)
    tod_game_enable_endgame(game, difficulty, opts->hardcore, opts->endgame_seed,
                            opts->start_depth, p->has_profile ? &p->profile : NULL, p->g->clan_id);
  tod_game_set_canvas_size(game, p->canvas.w, p->canvas.h);
  if (next.coop_players > 1) tod_game_set_coop_players(game, (uint8_t)next.coop_players);
  tod_ai_attach(game);
  tod_game_shutdown(p->g);
  free(p->g);
  tod_vfs *old_vfs = p->vfs;
  p->g = game;
  p->vfs = vfs;
  p->wv->vfs = vfs;
  p->wv->synced_level[0] = '\0';
  p->audio.vfs = vfs;
  opts->difficulty = difficulty;
  tod_audio_apply_level_reverb(&p->audio, game->level_name, opts->audio_reverb);
  tod_vfs_shutdown(old_vfs);
  return true;
fail:
  tod_game_shutdown(game);
  free(game);
  tod_vfs_shutdown(vfs);
  return false;
}

static int run_bench_fps(const char *gamedir, const launch_opts *opts,
                         unsigned long long seed, tod_rdrv rdrv, long n_frames)
{
  play_session p = {0};
  int rc = 1;
  tod_presenter_want_vsync(false);
  if (play_init(&p, gamedir, opts, seed, rdrv, false)) {
    tod_log(TOD_LOG_ERROR, "bench-fps: initialization failed");
    goto done;
  }
  tod_ai_attach(p.g);
  tod_game_cmd cmd = idle;
  uint64_t start = 0, elapsed = 0;
  long rendered = 0;
  for (long frame = -10; frame < n_frames; ++frame) {
    if (tod_window_pump_events()) break;
    if (frame == 0) start = tod_now_ns();
    tod_world_view_render(p.wv, &p.canvas, p.g);
    if (tod_presenter_present_rgba(&p.pres, p.canvas.rgba, p.canvas.w,
                                   p.canvas.h, p.canvas.stride)) goto done;
    if (frame >= 0) ++rendered;
    if (frame % 2 == 0) {
      cmd.move_dx = ((frame / 240) % 2 == 0) ? 1 : -1;
      tod_game_tick(p.g, &cmd);
    }
  }
  if (rendered) elapsed = tod_now_ns() - start;
  double ms = (double)elapsed / 1000000.0;
  printf("bench-fps: frames=%ld elapsed_ms=%.2f avg_ms=%.2f fps=%.1f driver=%s\n",
         rendered, ms, rendered ? ms / (double)rendered : 0.0,
         elapsed ? (double)rendered * 1000000000.0 / (double)elapsed : 0.0,
         tod_rdrv_name(tod_presenter_active(&p.pres)));
  rc = 0;
done:
  if (play_shutdown(&p)) rc = 1;
  return rc;
}

static int run_playable(const char *gamedir, launch_opts *opts,
                        const char *load_path, const char *quick, const char *autosave,
                        unsigned long long seed, tod_rdrv rdrv, uint32_t tick_hz,
                        const char *settings_path,
                        const tod_settings *settings, tod_tickclock *tc)
{
  play_session p = {0};
  async_saver saver = {0};
  bool focus_muted = false;
  tod_input input;
  uint8_t prev_keys[TOD_KEY_COUNT] = {0};
  uint32_t prev_mouse = 0;
  bool lmb_world_held = false;
  int32_t lmb_last_x = 0, lmb_last_y = 0, cast_buf_wx = 0, cast_buf_wy = 0;
  uint32_t lmb_steer_cd = 0;
  uint8_t atk_buf_ticks = 0, cast_buf_ticks = 0;
  bool prev_lalt = false, prev_hc_dead = false;
  tod_bink_player *movie = NULL;
  tod_bink_audio_job *movie_audio_job = NULL;
  bool movie_audio_loading = false;
  char movie_name[96] = {0};
  uint8_t *movie_pixels = NULL;
  bool movie_decoder = false;
  uint32_t movie_fps_num = 30, movie_fps_den = 1;
  uint64_t movie_start_ns = 0;
  int rc = 1, inv_slot = 0, stash_slot = 0;
  int inv_hero = 0;
  const bool resuming_save = load_path != NULL && *load_path != '\0';
  bool quick_saved = resuming_save && strcmp(quick, load_path) == 0;
  bool autosave_saved = false;
  bool autosave_pending = false;
  const uint32_t autosave_interval = tick_hz * 120u;
  uint32_t autosave_ticks = 0;
  if (play_init(&p, gamedir, opts, seed, rdrv, resuming_save) ||
      (load_path && save_game(p.g, load_path, true)))
    goto done;
  if (!async_saver_init(&saver))
    tod_log(TOD_LOG_WARN, "autosave thread unavailable; using synchronous saves");
  tod_game *g = p.g;
  tod_ai_attach(g);
  if (tod_audio_init(&p.audio, p.vfs, !opts->no_audio) != 0)
    goto done;
  p.has_audio = true;
  p.wv->show_title = !opts->skip_title && !resuming_save && !opts->start_level && !opts->endgame;
  tod_audio_set_volumes(&p.audio, opts->audio_master, opts->audio_music,
                        opts->audio_sfx, opts->audio_mute);
  tod_audio_apply_level_reverb(&p.audio, p.wv->show_title ? TOD_START_LEVEL : g->level_name,
                               opts->audio_reverb);
  snprintf(p.audio_music_level, sizeof p.audio_music_level, "%s", g->level_name);
  if (p.has_profile && p.profile_dir && g->profile_needs_commit) {
    if (commit_profile(&p) != 0) {
      tod_log(TOD_LOG_ERROR, "Fatal: could not persist vault crash recovery");
      rc = 1;
      goto done;
    }
    g->profile_needs_commit = false;
  }
  tod_world_view *wv = p.wv;
  tod_canvas *c = &p.canvas;
  wv->movie_count = tod_bink_list_vfs(p.vfs, wv->movie_paths, 20);
  wv->selected_diff = (uint8_t)opts->difficulty;
  if (wv->show_title) tod_audio_play_menu_music(&p.audio);
  else tod_audio_play_level_music(&p.audio, &g->world_ini, g->level_name);
  uint64_t prev_vault_seq = g->vault_seq;
  tod_game_set_canvas_size(g, c->w, c->h);
  tod_input_init(&input);
  tod_input_load_bindings(&input, settings);
  if (wv->show_title) tod_input_set_context(&input, TOD_CTX_MENU);
  tod_log(TOD_LOG_INFO, "playable: %u Hz fixed tick", tick_hz);
  tod_window_set_cursor_visible(wv->show_title || !(wv->ui.loaded && wv->ui.cursor_game.rgba &&
                                  c->w >= 800 && c->h >= 600));
  uint64_t last = tod_now_ns();
  while (!tod_window_pump_events()) {
    uint64_t frame_start = tod_now_ns();
    tod_audio_poll(&p.audio);
    if (p.pres.w != c->w || p.pres.h != c->h) {
      tod_canvas resized;
      if (tod_canvas_init(&resized, p.pres.w, p.pres.h))
        goto done;
      tod_canvas_free(c);
      *c = resized;
      tod_game_set_canvas_size(g, c->w, c->h);
      tod_window_set_cursor_visible(wv->show_title || !(wv->ui.loaded && wv->ui.cursor_game.rgba &&
                                      c->w >= 800 && c->h >= 600));
    }
    tod_input_set_viewport(&input, c->w, c->h);
    tod_input_pump(&input);
    if (input.pad_event) {
      char msg[128];
      snprintf(msg, sizeof msg, "Controller %s: %s", input.pad_event > 0 ? "connected" : "disconnected", input.pad_event_name);
      tod_game_push_msg(g, msg);
      input.pad_event = 0;
    }
    bool focus_pause = opts->pause_unfocused && !input.focused;
    if (focus_pause != focus_muted) {
      tod_audio_set_volumes(&p.audio, opts->audio_master, opts->audio_music,
                            opts->audio_sfx, focus_pause ? true : opts->audio_mute);
      focus_muted = focus_pause;
    }
    const tod_cmd *live_mouse = tod_input_cmd(&input, TOD_SEAT_MKB);
    wv->mouse_x = (int)live_mouse->pointer_x;
    wv->mouse_y = (int)live_mouse->pointer_y;
    wv->alt_held = input.key_held[TOD_KEY_LALT] || input.key_held[TOD_KEY_RALT];
    uint64_t now = tod_now_ns();
    uint32_t due = focus_pause ? 0 : tod_tickclock_advance(tc, now - last);
    if (focus_pause && wv->playing_movie && !movie_audio_loading && movie_start_ns && now > last) movie_start_ns += (now - last);
    last = now;
    bool screenshot = false;
    for (uint32_t t = 0; t < due; ++t) {
      int32_t wheel = tod_input_take_wheel(&input);
      bool ui_toggled = false;
      tod_game_cmd cmd = idle;
      cmd.auto_loot_mode = opts->auto_loot ? TOD_AUTOLOOT_CONSUMABLES : TOD_AUTOLOOT_OFF;
      const tod_cmd *mouse = tod_input_cmd(&input, TOD_SEAT_MKB);
      int mx = (int)mouse->pointer_x, my = (int)mouse->pointer_y;
      uint32_t clicks = input.mouse_pressed | (mouse->pointer_buttons & ~prev_mouse);
#define EDGE(k) (input.key_pressed[TOD_KEY_##k] || (input.key_held[TOD_KEY_##k] && !prev_keys[TOD_KEY_##k]))
#define ACTION(a) (UINT32_C(1) << TOD_ACT_##a)
      bool interact = EDGE(U) || EDGE(RETURN);
      bool left = (clicks & 1u) || (!EDGE(RETURN) && (mouse->pressed & ACTION(GAME_PRIMARY)));
      bool lalt = input.key_held[TOD_KEY_LALT] != 0;
      if (EDGE(F8)) {
        opts->enhanced = !opts->enhanced;
        tod_world_view_set_classic(p.wv, !opts->enhanced);
        tod_presenter_set_bloom(&p.pres, opts->enhanced ? opts->bloom : false);
        persist_ini_setting(settings_path, "video", "enhanced", opts->enhanced ? "1" : "0");
        tod_game_push_msg(g, opts->enhanced ? "Graphics: Enhanced" : "Graphics: Classic (2001)");
      }
      if (EDGE(F11)) {
        if (SDL_GetModState() & KMOD_CTRL) {
          opts->bloom = !opts->bloom;
          tod_presenter_set_bloom(&p.pres, opts->enhanced ? opts->bloom : false);
          persist_ini_setting(settings_path, "video", "bloom", opts->bloom ? "1" : "0");
          tod_game_push_msg(g, opts->bloom ? "Bloom: On" : "Bloom: Off");
        } else if (input.key_held[TOD_KEY_LSHIFT] || input.key_held[TOD_KEY_RSHIFT]) {
          tod_display_mode mode = tod_presenter_display(&p.pres);
          mode = (tod_display_mode)((mode + 1) % TOD_DISP_COUNT);
          tod_presenter_set_display(&p.pres, mode);
          const char *name = tod_display_mode_name(mode);
          persist_ini_setting(settings_path, "video", "display", name);
          char msg[64];
          snprintf(msg, sizeof msg, "Display: %s", name);
          tod_game_push_msg(g, msg);
        } else {
          tod_window_set_fullscreen(&p.win, !tod_window_is_fullscreen(&p.win));
          persist_ini_setting(settings_path, "video", "fullscreen",
                              tod_window_is_fullscreen(&p.win) ? "1" : "0");
        }
        if (wv->show_options)
          refresh_options_state(&p, opts, quick);
      }
      if (EDGE(F12)) screenshot = true;
      uint32_t pad_pressed = 0;
      for (int seat = 1; seat < TOD_SEATS; ++seat) {
        const tod_cmd *pad = tod_input_cmd(&input, seat);
        if (pad)
          pad_pressed |= pad->pressed;
      }
      bool escape = EDGE(ESCAPE);
      bool toggle_options = EDGE(O) || (pad_pressed & ACTION(PAUSE));
      bool options_tick = wv->show_options || toggle_options || (escape && !modal_open(wv) && !g->quests.dlg_active);
      if (wv->show_title && !wv->show_options) options_tick = false;
      if (wv->playing_movie) {
        bool finish_movie = escape || EDGE(SPACE) || EDGE(RETURN) || clicks ||
                            (pad_pressed & ACTION(MENU_CANCEL)) || (pad_pressed & ACTION(MENU_CONFIRM));
        if (!finish_movie && movie_audio_loading) {
          int status = tod_bink_audio_step(movie_audio_job);
          if (status != 0) {
            uint8_t *wav = NULL; size_t wav_len = 0;
            if (status < 0 || !tod_bink_audio_take_wav(movie_audio_job, &wav, &wav_len) ||
                tod_audio_play_music_wav(&p.audio, wav, wav_len, false) != 0) {
              tod_log(TOD_LOG_WARN, "cinematics: audio track unavailable for %s", movie_name);
              snprintf(wv->movie_title, sizeof wv->movie_title, "%.42s (audio unavailable)", movie_name);
            } else {
              snprintf(wv->movie_title, sizeof wv->movie_title, "%.63s", movie_name);
            }
            free(wav);
            tod_bink_audio_close(movie_audio_job); movie_audio_job = NULL;
            movie_audio_loading = false;
            movie_start_ns = tod_now_ns();
          }
        }
        uint64_t elapsed_ms = (tod_now_ns() - movie_start_ns) / 1000000ULL;
        uint64_t target_frame = elapsed_ms > UINT64_MAX / movie_fps_num ? UINT64_MAX :
            elapsed_ms * movie_fps_num / ((uint64_t)movie_fps_den * 1000ULL);
        for (int advanced = 0; !finish_movie && !movie_audio_loading && advanced < 6 &&
             wv->movie_frame <= target_frame; ++advanced) {
          if (wv->movie_frame >= wv->movie_total_frames ||
              (movie_decoder && !tod_bink_player_next_rgba(movie, movie_pixels,
                  (size_t)wv->movie_w * wv->movie_h * 4u, NULL, NULL))) {
            finish_movie = true;
            break;
          }
          ++wv->movie_frame;
          if (movie_decoder) wv->movie_rgba = movie_pixels;
        }
        if (finish_movie) {
          tod_bink_audio_close(movie_audio_job); movie_audio_job = NULL;
          movie_audio_loading = false;
          tod_bink_player_close(movie); movie = NULL;
          free(movie_pixels); movie_pixels = NULL; wv->movie_rgba = NULL;
          wv->playing_movie = false;
          wv->movie_title[0] = '\0';
          tod_audio_play_menu_music(&p.audio);
        }
        options_tick = true;
        goto finish_input;
      }
      if (wv->show_title && !wv->show_options) {
        if (wv->title_view == 3) {
          const Uint8 *keys = SDL_GetKeyboardState(NULL);
          float credits_end = (float)c->h + (float)(wv->credits_lines ? wv->credits_lines : 1) * (wv->font.glyph_h + 6);
          wv->credits_scroll -= (float)wheel * 28.0f;
          wv->credits_scroll += 0.8f;
          wv->credits_scroll += (keys[SDL_SCANCODE_DOWN] - keys[SDL_SCANCODE_UP]) * 3.0f;
          wv->credits_scroll += (keys[SDL_SCANCODE_PAGEDOWN] - keys[SDL_SCANCODE_PAGEUP]) * 12.0f;
          if (wv->credits_scroll < 0.0f) wv->credits_scroll = 0.0f;
          if (wv->credits_scroll > credits_end) wv->credits_scroll = credits_end;
          if (escape || EDGE(RETURN) || EDGE(SPACE) || clicks || (pad_pressed & (ACTION(MENU_CONFIRM) | ACTION(MENU_CANCEL)))) {
            wv->title_view = 0; wv->title_cursor = 5;
          }
          options_tick = true; goto finish_input;
        }
        int count = wv->title_view == 0 ? 7 : wv->title_view == 1 ? 3 : (int)wv->movie_count + 1;
        int move = (EDGE(DOWN) || (pad_pressed & ACTION(MENU_DOWN))) -
                   (EDGE(UP) || (pad_pressed & ACTION(MENU_UP)));
        wv->title_cursor = (int8_t)(((wv->title_cursor + move - wheel % count) % count + count) % count);
        int hit = tod_world_view_title_hit(wv, c->w, c->h, mx, my);
        if (hit >= 0 && clicks) wv->title_cursor = (int8_t)hit;
        bool confirm = EDGE(RETURN) || (pad_pressed & ACTION(MENU_CONFIRM)) || (hit >= 0 && clicks);
        if (escape || (pad_pressed & ACTION(MENU_CANCEL))) {
          if (wv->title_view) { wv->title_view = 0; wv->title_cursor = 0; wv->movie_title[0] = '\0'; }
          else { rc = 0; goto done; }
        } else if (confirm) {
          int row = wv->title_cursor;
          if (wv->title_view == 0) {
            if (row == 0 || row == 3) { wv->title_view = row == 0 ? 1 : 2; wv->title_cursor = 0; wv->movie_title[0] = '\0'; }
            else if (row == 1) {
              async_saver_flush(&saver);
              if (autosave && reload_checkpoint(&p, autosave) == 0) {
                leave_title(&p, wv, g, c, opts);
              } else snprintf(wv->movie_title, sizeof wv->movie_title, "Autosave unavailable");
            } else if (row == 2) {
              uint64_t clan_id;
              if (init_endgame_profile(&p, opts, false, &clan_id) != 0) {
                snprintf(wv->movie_title, sizeof wv->movie_title, "Endgame profile/hardcore setup unavailable");
              } else {
                tod_game_enable_endgame(g, opts->difficulty, opts->hardcore, opts->endgame_seed, opts->start_depth, p.has_profile ? &p.profile : NULL, clan_id);
                leave_title(&p, wv, g, c, opts);
              }
            } else if (row == 4) { wv->show_options = true; refresh_options_state(&p, opts, quick); }
            else if (row == 5) tod_world_view_open_credits(wv);
            else { rc = 0; goto done; }
          } else if (wv->title_view == 1) {
            if (row == 0) wv->selected_diff = (wv->selected_diff + 1) % 4;
            else if (row == 1) {
              if (!title_change_difficulty(&p, gamedir, opts, (tod_difficulty)wv->selected_diff, seed)) {
                snprintf(wv->movie_title, sizeof wv->movie_title, "Difficulty overlay unavailable or invalid");
                options_tick = true; goto finish_input;
              }
              g = p.g;
              g->difficulty = (tod_difficulty)wv->selected_diff;
              char msg[80]; static const char *const diffs[] = {"Base", "Easy", "Medium", "Hard"};
              snprintf(msg, sizeof msg, "New Campaign (difficulty: %s)", diffs[wv->selected_diff]);
              tod_game_push_msg(g, msg); leave_title(&p, wv, g, c, opts);
            } else { wv->title_view = 0; wv->title_cursor = 0; wv->movie_title[0] = '\0'; }
          } else if ((size_t)row == wv->movie_count) { wv->title_view = 0; wv->title_cursor = 0; wv->movie_title[0] = '\0'; }
          else {
            uint8_t *bytes = NULL; size_t len = 0;
            if (tod_vfs_read_all(p.vfs, wv->movie_paths[row], 512u * 1024u * 1024u, &bytes, &len) == TOD_VFS_OK)
              movie = tod_bink_player_open(bytes, len);
            movie_decoder = false;
            if (movie)
              tod_bink_player_info(movie, &wv->movie_w, &wv->movie_h, &wv->movie_total_frames, &movie_fps_num, &movie_fps_den, &movie_decoder);
            if (!movie || !movie_decoder) {
              tod_bink_player_close(movie); movie = NULL;
              snprintf(wv->movie_title, sizeof wv->movie_title, "Unsupported cinematic format");
            } else {
              size_t pixels = (size_t)wv->movie_w * wv->movie_h;
              if (pixels <= (64u * 1024u * 1024u) / 4u) movie_pixels = malloc(pixels * 4u);
              if (!movie_pixels || !tod_bink_player_next_rgba(movie, movie_pixels, pixels * 4u, NULL, NULL)) {
                free(movie_pixels); movie_pixels = NULL;
                tod_bink_player_close(movie); movie = NULL;
                snprintf(wv->movie_title, sizeof wv->movie_title, "Cinematic allocation failed");
              } else {
                tod_audio_stop_music(&p.audio);
                const char *name = strrchr(wv->movie_paths[row], '/');
                snprintf(movie_name, sizeof movie_name, "%s", name ? name + 1 : wv->movie_paths[row]);
                bool has_audio = tod_bink_player_has_audio(movie);
                movie_audio_job = has_audio ? tod_bink_audio_start(bytes, len) : NULL;
                movie_audio_loading = movie_audio_job != NULL;
                if (movie_audio_loading) {
                  snprintf(wv->movie_title, sizeof wv->movie_title, "Loading cinematic audio...");
                } else if (has_audio) {
                  tod_log(TOD_LOG_WARN, "cinematics: audio track unavailable for %s", movie_name);
                  snprintf(wv->movie_title, sizeof wv->movie_title, "%.42s (audio unavailable)", movie_name);
                } else {
                  snprintf(wv->movie_title, sizeof wv->movie_title, "%.63s", movie_name);
                }
                wv->movie_frame = 1; wv->movie_rgba = movie_pixels; wv->playing_movie = true;
                if (!movie_audio_loading) movie_start_ns = tod_now_ns();
              }
            }
            free(bytes);
          }
        }
        options_tick = true;
        goto finish_input;
      }
      char slot_path[4096];
      const char *reload_path = NULL;
      int reload_slot = 0;
      if (options_tick) {
        if (!wv->show_options) {
          toggle_modal(wv, &wv->show_options);
          refresh_options_state(&p, opts, quick);
          tod_input_set_context(&input, TOD_CTX_MENU);
          tod_audio_play_ui_click(&p.audio, false);
        } else {
          int row = wv->options_cursor;
          int hit_row = -1;
          tod_wv_modal_hit hit = TOD_WV_MOD_NONE;
          bool confirm = EDGE(RETURN) || (pad_pressed & ACTION(MENU_CONFIRM));
          bool dec = EDGE(LEFT) || (pad_pressed & ACTION(MENU_LEFT));
          bool inc = EDGE(RIGHT) || (pad_pressed & ACTION(MENU_RIGHT));
          if (escape || toggle_options || (pad_pressed & ACTION(MENU_CANCEL))) {
            hit = TOD_WV_MOD_OPT_RESUME;
          } else if ((input.mouse_pressed & 1u) ||
                     (!EDGE(RETURN) && (mouse->pressed & ACTION(MENU_CONFIRM)))) {
            hit = tod_world_view_modal_hit(wv, g, c->w, c->h, mx, my, &hit_row);
            if (hit_row >= 0)
              row = hit_row + (hit == TOD_WV_MOD_OPT_SAVE || hit == TOD_WV_MOD_OPT_LOAD
                               ? TOD_OPT_SLOT_BASE : 0);
          } else {
            int move = (EDGE(DOWN) || (pad_pressed & ACTION(MENU_DOWN))) -
                       (EDGE(UP) || (pad_pressed & ACTION(MENU_UP)));
            row = ((row + move - wheel % TOD_OPT_ROW_COUNT) % TOD_OPT_ROW_COUNT + TOD_OPT_ROW_COUNT) % TOD_OPT_ROW_COUNT;
            if (row < TOD_OPT_SLOT_BASE) {
              if (dec) hit = TOD_WV_MOD_OPT_DEC;
              else if (inc || confirm) hit = TOD_WV_MOD_OPT_INC;
            } else if (row < TOD_OPT_RESUME) {
              bool occupied = wv->opt_state.slots[row - TOD_OPT_SLOT_BASE].occupied;
              if (dec || (confirm && !occupied)) hit = TOD_WV_MOD_OPT_SAVE;
              else if (inc || confirm) hit = TOD_WV_MOD_OPT_LOAD;
            } else if (confirm) {
              hit = row == TOD_OPT_RESUME ? TOD_WV_MOD_OPT_RESUME : TOD_WV_MOD_OPT_QUIT;
            }
          }
          if (row != wv->options_cursor || (hit != TOD_WV_MOD_NONE && hit != TOD_WV_MOD_BG))
            tod_audio_play_ui_click(&p.audio, hit == TOD_WV_MOD_OPT_SAVE || hit == TOD_WV_MOD_OPT_LOAD);
          wv->options_cursor = (int8_t)row;
          if (hit == TOD_WV_MOD_OPT_DEC || hit == TOD_WV_MOD_OPT_INC) {
            adjust_option(&p, opts, settings_path, row, hit == TOD_WV_MOD_OPT_DEC ? -1 : 1);
            refresh_options_state(&p, opts, quick);
          } else if (((hit == TOD_WV_MOD_OPT_SAVE && !wv->show_title) || hit == TOD_WV_MOD_OPT_LOAD) &&
                     !wv->opt_state.hardcore_locked) {
            int slot = row - TOD_OPT_SLOT_BASE;
            if (hit == TOD_WV_MOD_OPT_SAVE || wv->opt_state.slots[slot].occupied) {
              if (!save_slot_path(quick, slot + 1, slot_path, sizeof slot_path)) {
                tod_game_push_msg(g, "Save path too long");
              } else if (hit == TOD_WV_MOD_OPT_SAVE) {
                bool slot_saved = false;
                async_saver_flush(&saver);
                if (save_checkpoint(&p, slot_path, &slot_saved) == -2)
                  goto done;
                if (slot_saved) {
                  char msg[32];
                  snprintf(msg, sizeof msg, "Saved to Slot %d", slot + 1);
                  tod_game_push_msg(g, msg);
                  quick_saved |= strcmp(slot_path, quick) == 0;
                }
                refresh_options_state(&p, opts, quick);
              } else {
                reload_path = slot_path;
                reload_slot = slot + 1;
              }
            }
          } else if (hit == TOD_WV_MOD_CLOSE || hit == TOD_WV_MOD_OPT_RESUME) {
            close_modals(wv);
          } else if (hit == TOD_WV_MOD_OPT_QUIT) {
            rc = 0;
            goto done;
          }
        }
      } else {
        if (EDGE(F5) && !g->hardcore_dead) {
          async_saver_flush(&saver);
          int saved = save_checkpoint(&p, quick, &quick_saved);
          if (saved == -2)
            goto done;
          if (saved == 0)
            tod_game_push_msg(g, "Game saved");
        }
        if (EDGE(F9) && !g->hardcore_dead)
          reload_path = quick;
      }
      if (reload_path) {
        async_saver_flush(&saver);
        int loaded = reload_checkpoint(&p, reload_path);
        if (loaded == -2)
          goto done;
        if (loaded == 0) {
          tod_audio_apply_level_reverb(&p.audio, g->level_name, opts->audio_reverb);
          if (wv->show_title) leave_title(&p, wv, g, c, opts);
          quick_saved = strcmp(quick, reload_path) == 0;
          autosave_pending = false;
          prev_vault_seq = g->vault_seq;
          prev_hc_dead = g->hardcore_dead;
          if (reload_slot) {
            char msg[32];
            snprintf(msg, sizeof msg, "Loaded Slot %d", reload_slot);
            close_modals(wv);
            tod_game_push_msg(g, msg);
          }
        } else if (reload_slot) {
          tod_game_push_msg(g, "Load failed");
        }
        if (reload_slot)
          refresh_options_state(&p, opts, quick);
      }
      if (options_tick)
        goto finish_input;

      bool *modal = NULL;
      if (EDGE(F1)) modal = &wv->show_help;
      if (EDGE(I)) { ui_toggled = true; toggle_side_modal(wv, &wv->show_inv); if ((wv->show_inv || wv->show_stats) && g->coop_players <= 1) inv_hero = g->active_hero; }
      if (EDGE(K)) modal = &wv->show_spells;
      if (EDGE(T)) modal = &wv->show_tactics;
      if (EDGE(P)) modal = &wv->show_portals;
      if (EDGE(V)) modal = &wv->show_stash;
      if (EDGE(C)) {
        ui_toggled = true;
        if (g->endgame_enabled) modal = &wv->show_cube;
        else { toggle_side_modal(wv, &wv->show_stats); if ((wv->show_inv || wv->show_stats) && g->coop_players <= 1) inv_hero = g->active_hero; }
      }
      if (EDGE(TAB)) { ui_toggled = true; toggle_side_modal(wv, &wv->show_stats); if ((wv->show_inv || wv->show_stats) && g->coop_players <= 1) inv_hero = g->active_hero; }
      if (EDGE(X)) modal = &wv->show_codex;
      if (EDGE(B)) { ui_toggled = true; toggle_service(wv, &p.audio, g, 2); }
      if (EDGE(N)) { ui_toggled = true; toggle_service(wv, &p.audio, g, 3); }
      if (EDGE(Y)) { ui_toggled = true; toggle_service(wv, &p.audio, g, 1); }
      if (EDGE(M)) {
        if (input.key_held[TOD_KEY_LSHIFT] || input.key_held[TOD_KEY_RSHIFT]) {
          static const char *const messages[] = {"Automap Opacity: 100%", "Automap Opacity: 75%", "Automap Opacity: 45%"};
          wv->automap_opacity = (uint8_t)((wv->automap_opacity + 1u) % 3u);
          tod_game_push_msg(g, messages[wv->automap_opacity]);
        } else { ui_toggled = true; wv->show_map = !wv->show_map; }
      }
      if (EDGE(Q)) { ui_toggled = true; toggle_modal(wv, &wv->show_quests); }
      if (modal) {
        ui_toggled = true;
        toggle_modal(wv, modal);
        if ((wv->show_inv || wv->show_stats) && g->coop_players <= 1)
          inv_hero = g->active_hero;
      }
      if (escape && g->quests.dlg_active && !modal_open(wv))
        cmd.dismiss_dialogue = true;
      if (escape) {
        if (modal_open(wv)) ui_toggled = true;
        close_modals(wv);
      }
      bool any_modal = modal_open(wv);
      bool dismiss_space = false;
      if (!any_modal && g->quests.dlg_active && EDGE(SPACE) && g->active_hero < TOD_GAME_PARTY) {
        const tod_game_hero *hero = &g->party[g->active_hero];
        bool hostile_in_range = false;
        for (size_t i = 0; i < g->actor_count; ++i) {
          const tod_game_actor *a = &g->actors[i];
          if (!a->active || !a->alive || !a->hostile) continue;
          int64_t dx = (int64_t)px(a->x) - px(hero->x);
          int64_t dy = (int64_t)px(a->y) - px(hero->y);
          int64_t range = hero->range_px;
          if (range >= 0 && dx >= -range && dx <= range && dy >= -range && dy <= range &&
              dx * dx + dy * dy <= range * range) { hostile_in_range = true; break; }
        }
        dismiss_space = !hostile_in_range;
        cmd.dismiss_dialogue |= dismiss_space;
      }
      if (!any_modal && EDGE(F))
        cmd.set_formation = (uint8_t)(((g->ai.formation + 1) % TOD_FORM_COUNT) + 1);
      if (wv->show_stats && !wv->show_inv) {
        int delta = (int)EDGE(RIGHT) - (int)EDGE(LEFT);
        inv_hero = (inv_hero + delta + TOD_GAME_PARTY) % TOD_GAME_PARTY;
      }
      for (int i = 0; i < TOD_GAME_PARTY; ++i)
        if (input.key_pressed[TOD_KEY_1 + i] || (input.key_held[TOD_KEY_1 + i] && !prev_keys[TOD_KEY_1 + i])) {
          if (wv->show_portals) {
            bool orig_portals = tod_world_view_orig_modal_ready(wv, c->w, c->h);
            size_t base = orig_portals ? (size_t)wv->portal_page * 5u : 0u;
            if (base >= g->gate_count) base = 0;
            size_t gidx = base + (size_t)i;
            if (gidx < g->gate_count) cmd.teleport_gate_idx = (int8_t)gidx;
          } else if (wv->show_stash) {
            if (!g->hardcore_dead) cmd.stash_transfer_idx = (int8_t)(i + 1);
          } else if (wv->show_cube) {
            cmd.cube_recipe = (int8_t)(i + 1);
          } else if (wv->show_stats && !wv->show_inv) {
            if (g->party[inv_hero].stat_points > 0) {
              cmd.spend_stat = (uint8_t)(i + 1);
              cmd.spend_stat_hero = (uint8_t)(inv_hero + 1);
            } else {
              inv_hero = i;
            }
          } else if (wv->show_inv) {
            inv_hero = i;
          } else if (!any_modal && g->coop_players <= 1) {
            cmd.select_hero = (int8_t)i;
          }
        }
      if (wv->show_stats && !wv->show_inv && EDGE(5) && g->party[inv_hero].stat_points > 0) {
        cmd.spend_stat = TOD_STAT_KI;
        cmd.spend_stat_hero = (uint8_t)(inv_hero + 1);
      }
      wv->inv_target_hero = (int8_t)inv_hero;
      bool modal_consumed = false;
      int mod_row = -1;
      tod_wv_modal_hit mhit = (left && any_modal)
                              ? tod_world_view_modal_hit(wv, g, c->w, c->h, mx, my, &mod_row)
                              : TOD_WV_MOD_NONE;
      if (mhit != TOD_WV_MOD_NONE) modal_consumed = true;
      if (wv->show_stats && mhit == TOD_WV_MOD_OPT_INC && mod_row >= 1 && mod_row <= 5 &&
          g->party[inv_hero].stat_points > 0) {
        cmd.spend_stat = (uint8_t)mod_row;
        cmd.spend_stat_hero = (uint8_t)(inv_hero + 1);
      }
      if (mhit == TOD_WV_MOD_CLOSE) {
        if (wv->show_stats && wv->show_inv) {
          if (mx < (c->w - 800) / 2 + 400) wv->show_stats = false;
          else wv->show_inv = false;
        } else {
          close_modals(wv);
        }
      } else if (mhit == TOD_WV_MOD_PREV_HERO) {
        inv_hero = (inv_hero + TOD_GAME_PARTY - 1) % TOD_GAME_PARTY;
        wv->inv_target_hero = (int8_t)inv_hero;
      } else if (mhit == TOD_WV_MOD_NEXT_HERO) {
        inv_hero = (inv_hero + 1) % TOD_GAME_PARTY;
        wv->inv_target_hero = (int8_t)inv_hero;
      } else if (mhit == TOD_WV_MOD_OPEN_CUBE) {
        toggle_modal(wv, g->endgame_enabled ? &wv->show_cube : &wv->show_stats);
      } else if (mhit == TOD_WV_MOD_OPEN_STASH) {
        toggle_modal(wv, g->endgame_enabled ? &wv->show_stash : &wv->show_portals);
      } else if (mhit == TOD_WV_MOD_PORTAL_TAB && mod_row >= 0 && mod_row < 4) {
        wv->portal_page = (uint8_t)mod_row;
      }
      any_modal = modal_open(wv);
      bool hud_consumed = false;
      if (left && !modal_consumed) {
        tod_wv_hud_action hact = tod_world_view_hud_hit(wv, g, c->w, c->h, mx, my);
        if (hact != TOD_WV_HUD_NONE) {
          hud_consumed = true;
          if (hact >= TOD_WV_HUD_HERO_0 && hact <= TOD_WV_HUD_HERO_3) {
            int hi = (int)(hact - TOD_WV_HUD_HERO_0);
            if (wv->show_inv || wv->show_stats) inv_hero = hi;
            else if (g->coop_players <= 1) cmd.select_hero = (int8_t)hi;
          } else if (hact == TOD_WV_HUD_STATS) {
            toggle_side_modal(wv, &wv->show_stats);
            if (wv->show_stats && g->coop_players <= 1) inv_hero = g->active_hero;
          } else if (hact == TOD_WV_HUD_TASK_TACTICS) {
            toggle_modal(wv, &wv->show_tactics);
          } else if (hact == TOD_WV_HUD_INV) {
            toggle_side_modal(wv, &wv->show_inv);
            if (wv->show_inv && g->coop_players <= 1) inv_hero = g->active_hero;
          } else if (hact == TOD_WV_HUD_SWITCH_WPN) {
            int cur_wpn = -1, next_wpn = -1;
            for (int i = 0; i < TOD_GAME_INV_MAX; ++i) {
              const tod_game_item *item = &g->inv[i];
              if (item->occupied && item->equipped_by == (int8_t)g->active_hero &&
                  (item->kind == TOD_LOOT_SWORD || item->kind == TOD_LOOT_BOW)) {
                cur_wpn = i;
                break;
              }
            }
            for (int off = 1; off <= TOD_GAME_INV_MAX; ++off) {
              int i = ((cur_wpn >= 0 ? cur_wpn : -1) + off) % TOD_GAME_INV_MAX;
              const tod_game_item *item = &g->inv[i];
              if (item->occupied && item->equipped_by < 0 &&
                  (item->kind == TOD_LOOT_SWORD || item->kind == TOD_LOOT_BOW)) {
                next_wpn = i;
                break;
              }
            }
            if (next_wpn >= 0) {
              cmd.equip_inv_idx = (int8_t)next_wpn;
              cmd.equip_target = (uint8_t)(g->active_hero + 1);
            } else {
              toggle_side_modal(wv, &wv->show_inv);
              if (wv->show_inv && g->coop_players <= 1) inv_hero = g->active_hero;
            }
          } else if (hact == TOD_WV_HUD_TASKBAR) {
            wv->show_taskbar = !wv->show_taskbar;
          } else if (hact == TOD_WV_HUD_BELT_HP) {
            cmd.use_hp_potion = true;
          } else if (hact == TOD_WV_HUD_BELT_KI) {
            cmd.use_ki_potion = true;
          } else if (hact == TOD_WV_HUD_DAIMYO) {
            toggle_service(wv, &p.audio, g, 1);
          } else if (hact == TOD_WV_HUD_TASK_MAP) {
            wv->show_map = !wv->show_map;
          } else if (hact == TOD_WV_HUD_TASK_QUEST) {
            toggle_modal(wv, &wv->show_quests);
          } else if (hact == TOD_WV_HUD_TASK_SPELL) {
            toggle_modal(wv, &wv->show_spells);
          } else if (hact == TOD_WV_HUD_TASK_CHAT) {
            toggle_modal(wv, &wv->show_help);
          }
          wv->inv_target_hero = (int8_t)inv_hero;
          any_modal = modal_open(wv);
        }
      }
      if (ui_toggled || hud_consumed || modal_consumed)
        tod_audio_play_ui_click(&p.audio, mhit == TOD_WV_MOD_ROW);
      if (wv->show_tactics) {
        int idx = ((wv->tactics_cursor + EDGE(DOWN) - EDGE(UP) - wheel % 8) % 8 + 8) % 8;
        if (mhit == TOD_WV_MOD_ROW && mod_row >= 0 && mod_row < 8) idx = mod_row;
        wv->tactics_cursor = (int8_t)idx;
        if (EDGE(RETURN) || mhit == TOD_WV_MOD_ROW) {
          if (idx < 4) cmd.set_stance = (uint8_t)(idx + 1);
          else cmd.set_formation = (uint8_t)(idx - 4 + 1);
        }
      } else if (wv->show_service) {
        int rows = wv->show_service == 1 ? 11 : wv->show_service == 2 ? 7 : 7;
        int row = ((wv->service_cursor + EDGE(DOWN) - EDGE(UP) - wheel % rows) % rows + rows) % rows;
        if (mhit == TOD_WV_MOD_ROW && mod_row >= 0 && mod_row < rows) row = mod_row;
        wv->service_cursor = (int8_t)row;
        if (EDGE(RETURN) || mhit == TOD_WV_MOD_ROW) {
          if (wv->show_service == 1) {
            if (row < 3) { cmd.service_op = TOD_SVC_SWAP_RESERVE; cmd.service_arg0 = g->active_hero; cmd.service_arg1 = (uint8_t)row; }
            else if (row < 10) { cmd.service_op = TOD_SVC_REVIVE_HERO; cmd.service_arg0 = (uint8_t)(row - 3); }
            else { wv->show_service = 0; wv->show_portals = true; }
          } else if (wv->show_service == 2) {
            if (row < 4) cmd.service_op = (uint8_t)(TOD_SVC_SMITH_REPAIR_ALL + row);
            else if (row == 4 || row == 5) {
              int gear = -1, component = -1;
              for (int i = 0; i < TOD_GAME_INV_MAX; ++i) {
                const tod_game_item *item = &g->inv[i];
                if (!item->occupied) continue;
                if (gear < 0 && (item->kind == TOD_LOOT_SWORD || item->kind == TOD_LOOT_BOW || item->kind == TOD_LOOT_ARMOR)) gear = i;
                if (component < 0 && item->kind == TOD_LOOT_COMPONENT) component = i;
              }
              if (gear >= 0 && component >= 0) { cmd.service_op = row == 4 ? TOD_SVC_SMITH_CUSTOMIZE : TOD_SVC_SMITH_SOCKET; cmd.service_arg0 = (uint8_t)gear; cmd.service_arg1 = (uint8_t)component; }
            } else {
              for (int i = 0; i < TOD_GAME_INV_MAX; ++i)
                if (g->inv[i].occupied && g->inv[i].equipped_by < 0) { cmd.service_op = TOD_SVC_SMITH_SELL; cmd.service_arg0 = (uint8_t)i; break; }
            }
          } else if (row < 4) cmd.service_op = (uint8_t)(TOD_SVC_PRIEST_HEAL_PARTY + row);
          else if (row == 4) cmd.service_op = TOD_SVC_PRIEST_BUY_ANTIDOTE;
          else if (row == 5) cmd.service_op = TOD_SVC_PRIEST_BUY_RESTORATIVE;
          else {
            for (int i = 0; i < TOD_GAME_ROSTER_MAX; ++i) {
              const tod_game_hero *h = i < TOD_GAME_PARTY ? &g->party[i] : &g->reserves[i - TOD_GAME_PARTY];
              if (!h->alive) { cmd.service_op = TOD_SVC_REVIVE_HERO; cmd.service_arg0 = (uint8_t)i; break; }
            }
          }
        }
      } else if (wv->show_spells) {
        int step = EDGE(DOWN) - EDGE(UP) + (TOD_SPELL_COUNT / 2) * (EDGE(RIGHT) - EDGE(LEFT));
        int idx = ((wv->spell_cursor + step - wheel % TOD_SPELL_COUNT) % TOD_SPELL_COUNT + TOD_SPELL_COUNT) % TOD_SPELL_COUNT;
        if ((mhit == TOD_WV_MOD_ROW || mhit == TOD_WV_MOD_OPT_INC) && mod_row >= 0 && mod_row < TOD_SPELL_COUNT) idx = mod_row;
        wv->spell_cursor = (int8_t)idx;
        if (EDGE(U) || mhit == TOD_WV_MOD_OPT_INC) cmd.upgrade_spell_id = (uint8_t)(idx + 1);
        else if (EDGE(RETURN) || mhit == TOD_WV_MOD_ROW) {
          if (g->party[g->active_hero].spell_lvl[idx]) cmd.select_spell_id = (uint8_t)(idx + 1);
          else if (tod_spells_can_upgrade(g, g->active_hero, (tod_spell_id)idx)) cmd.upgrade_spell_id = (uint8_t)(idx + 1);
        }
      } else if (wv->show_inv) {
        bool orig_inv = tod_world_view_orig_modal_ready(wv, c->w, c->h);
        int step = orig_inv
                   ? (EDGE(RIGHT) - EDGE(LEFT)) + 10 * (EDGE(DOWN) - EDGE(UP))
                   : (EDGE(DOWN) - EDGE(UP)) + (TOD_GAME_INV_MAX / 2) * (EDGE(RIGHT) - EDGE(LEFT));
        inv_slot = ((inv_slot + step - wheel % TOD_GAME_INV_MAX) % TOD_GAME_INV_MAX + TOD_GAME_INV_MAX) % TOD_GAME_INV_MAX;
        int slot = (mhit == TOD_WV_MOD_ROW) ? mod_row : -1;
        if ((clicks & 4u) && !left) {
          int right_row = -1;
          if (tod_world_view_modal_hit(wv, g, c->w, c->h, mx, my, &right_row) == TOD_WV_MOD_ROW)
            slot = right_row;
        }
        if (slot == 30) {
          if (g->health_potions > 0) cmd.use_hp_potion = true;
          slot = -1;
        } else if (slot == 31) {
          if (g->ki_potions > 0) cmd.use_ki_potion = true;
          slot = -1;
        } else if (slot >= 0 && slot < TOD_GAME_INV_MAX) {
          inv_slot = slot;
        } else {
          slot = -1;
        }
        wv->inv_cursor = (int8_t)inv_slot;
        if (EDGE(G) && !g->hardcore_dead) cmd.inv_to_stash_idx = (int8_t)(inv_slot + 1);
        bool shift_click = slot >= 0 && left &&
                           (input.key_held[TOD_KEY_LSHIFT] || input.key_held[TOD_KEY_RSHIFT]);
        bool handled = false;
        if (shift_click && g->inv[inv_slot].occupied && !g->hardcore_dead) {
          const tod_game_item *item = &g->inv[inv_slot];
          if (p.has_profile && p.profile_dir && item->equipped_by < 0) {
            cmd.inv_to_stash_idx = (int8_t)(inv_slot + 1);
            tod_game_push_msg(g, "Sending item to Shared Vault");
            handled = true;
          } else if (tod_services_can_access(g, TOD_SVC_SMITH_REPAIR_ALL) && item->equipped_by < 0) {
            cmd.service_op = TOD_SVC_SMITH_SELL;
            cmd.service_arg0 = (uint8_t)inv_slot;
            tod_game_push_msg(g, "Sold item at blacksmith");
            handled = true;
          }
        }
        if (!handled && (slot >= 0 || interact)) {
          if (g->inv[inv_slot].occupied && g->inv[inv_slot].kind == TOD_LOOT_WAYSTONE) {
            if (tod_game_activate_waystone(g, inv_slot) == 0)
              close_modals(wv);
          } else {
            cmd.equip_inv_idx = (int8_t)inv_slot;
            cmd.equip_target = (uint8_t)(inv_hero + 1);
          }
        }
      } else if (wv->show_portals) {
        if (tod_world_view_orig_modal_ready(wv, c->w, c->h)) {
          size_t max_page = g->gate_count > 0 ? (g->gate_count - 1u) / 5u : 0u;
          if (max_page > 3u) max_page = 3u;
          if (wv->portal_page > max_page) wv->portal_page = (uint8_t)max_page;
          if (wheel > 0) wv->portal_page = (uint8_t)(wheel >= wv->portal_page ? 0 : wv->portal_page - wheel);
          if (wheel < 0) { int64_t page = (int64_t)wv->portal_page - wheel; wv->portal_page = (uint8_t)(page > (int64_t)max_page ? (int64_t)max_page : page); }
          if (EDGE(LEFT) && wv->portal_page > 0) --wv->portal_page;
          if (EDGE(RIGHT) && wv->portal_page < max_page) ++wv->portal_page;
        } else {
          wv->portal_page = 0;
        }
        int row = (mhit == TOD_WV_MOD_ROW) ? mod_row : -1;
        if (row >= 0) cmd.teleport_gate_idx = (int8_t)row;
        if (cmd.teleport_gate_idx >= 0) {
          wv->show_portals = false;
          wv->portal_page = 0;
        }
      } else if (wv->show_stash) {
        int rows = TOD_ENDGAME_STASH_MAX / 2;
        int step = EDGE(DOWN) - EDGE(UP) + rows * (EDGE(RIGHT) - EDGE(LEFT));
        stash_slot = ((stash_slot + step - wheel % TOD_ENDGAME_STASH_MAX) % TOD_ENDGAME_STASH_MAX + TOD_ENDGAME_STASH_MAX) % TOD_ENDGAME_STASH_MAX;
        int slot = (mhit == TOD_WV_MOD_ROW) ? mod_row : -1;
        if (slot >= 0) stash_slot = slot;
        wv->stash_cursor = (int8_t)stash_slot;
        if (!g->hardcore_dead && (slot >= 0 || interact))
          cmd.stash_transfer_idx = (int8_t)(stash_slot + 1);
      } else if (wv->show_cube) {
        int row = (mhit == TOD_WV_MOD_ROW) ? mod_row : -1;
        if (row >= 0) cmd.cube_recipe = (int8_t)(row + 1);
      } else if (!any_modal) {
        if (EDGE(F2)) { cmd.set_stance = TOD_STANCE_AGGRESSIVE + 1; tod_game_push_msg(g, "Tactics: Aggressive"); }
        if (EDGE(F3)) { cmd.set_stance = TOD_STANCE_DEFENSIVE + 1; tod_game_push_msg(g, "Tactics: Defensive"); }
        if (EDGE(F4)) { cmd.set_stance = TOD_STANCE_HOLD + 1; tod_game_push_msg(g, "Tactics: Hold Position"); }
        cmd.toggle_loot_highlight = EDGE(L) || lalt != prev_lalt;
        cmd.reset_world_pressed = EDGE(R);
        if (g->coop_players > 1) {
          cmd.move_dx = (int8_t)(!!input.key_held[TOD_KEY_D] - !!input.key_held[TOD_KEY_A]);
          cmd.move_dy = (int8_t)(!!input.key_held[TOD_KEY_S] - !!input.key_held[TOD_KEY_W]);
          cmd.attack_pressed = (EDGE(SPACE) && !dismiss_space) || (clicks & 4u);
          if (mouse->pressed & (ACTION(HERO_1) | ACTION(HERO_2) | ACTION(HERO_3) | ACTION(HERO_4))) {
            if (g->coop.cam_owner == 0) cmd.cam_accept |= 1u;
            else cmd.cam_request |= 1u;
          }
          for (int seat = 1; seat < g->coop_players; ++seat) {
            const tod_cmd *pad = tod_input_cmd(&input, seat);
            if (pad && (pad->pressed & (ACTION(HERO_1) | ACTION(HERO_2) |
                                        ACTION(HERO_3) | ACTION(HERO_4)))) {
              if (seat == g->coop.cam_owner) cmd.cam_accept |= 1u << seat;
              else cmd.cam_request |= 1u << seat;
            }
            float dx = pad ? pad->move_x : 0, dy = pad ? pad->move_y : 0;
            bool attack = pad && (pad->pressed & ACTION(GAME_PRIMARY));
            interact |= pad && (pad->pressed & ACTION(GAME_SECONDARY));
            if (seat == 1) {
              dx += !!input.key_held[TOD_KEY_RIGHT] - !!input.key_held[TOD_KEY_LEFT];
              dy += !!input.key_held[TOD_KEY_DOWN] - !!input.key_held[TOD_KEY_UP];
              attack |= EDGE(RSHIFT);
            }
            cmd.seat_move_dx[seat] = (int8_t)((dx > 0) - (dx < 0));
            cmd.seat_move_dy[seat] = (int8_t)((dy > 0) - (dy < 0));
            cmd.seat_attack[seat] = attack;
          }
        } else {
          float dx = mouse->move_x, dy = mouse->move_y;
          for (int seat = 1; seat < TOD_SEATS; ++seat) {
            const tod_cmd *pad = tod_input_cmd(&input, seat);
            if (!pad) continue;
            dx += pad->move_x;
            dy += pad->move_y;
            cmd.attack_pressed |= (pad->pressed & ACTION(GAME_PRIMARY)) != 0;
          }
          cmd.move_dx = (int8_t)((dx > 0) - (dx < 0));
          cmd.move_dy = (int8_t)((dy > 0) - (dy < 0));
          cmd.attack_pressed |= EDGE(SPACE) && !dismiss_space;
        }
        for (int seat = 1; seat < TOD_SEATS; ++seat) {
          const tod_cmd *pad = tod_input_cmd(&input, seat);
          int hi = g->coop_players > 1 ? seat : g->active_hero;
          if (!pad || !(pad->pressed & ACTION(GAME_PRIMARY)) ||
              (g->coop_players > 1 && hi >= g->coop_players) ||
              (g->coop_players <= 1 && left)) continue;
          const tod_game_hero *ph = &g->party[hi];
          if (g->coop_players <= 1 && ph->target_actor >= 0 &&
              (size_t)ph->target_actor < g->actor_count &&
              g->actors[ph->target_actor].active && g->actors[ph->target_actor].alive &&
              g->actors[ph->target_actor].hostile) continue;
          static const int8_t fx[8] = {0, 1, 1, 1, 0, -1, -1, -1};
          static const int8_t fy[8] = {-1, -1, 0, 1, 1, 1, 0, -1};
          int64_t best = 140 * 140 + 1;
          for (size_t i = 0; i < g->actor_count; ++i) {
            const tod_game_actor *a = &g->actors[i];
            if (!a->active || !a->alive || !a->hostile) continue;
            int64_t x = (int64_t)px(a->x) - px(ph->x), y = (int64_t)px(a->y) - px(ph->y);
            if (x < -140 || x > 140 || y < -140 || y > 140 || x * fx[ph->facing & 7u] + y * fy[ph->facing & 7u] <= 0) continue;
            int64_t d = x * x + y * y;
            if (d < best) { best = d; cmd.pad_target_valid[hi] = true; cmd.pad_target[hi] = (int32_t)i; }
          }
        }
        cmd.interact_pressed = interact;
        cmd.pickup_pressed = EDGE(G);
        cmd.use_hp_potion |= EDGE(H);
        cmd.use_ki_potion |= EDGE(J);
        cmd.use_antidote |= EDGE(5);
        cmd.use_restorative |= EDGE(6);
        tod_coop_hud hud;
        tod_coop_hud_layout(&hud, &g->coop, c->w, c->h);
        const tod_game_hero *hero = &g->party[g->active_hero];
        int32_t view_cam_x = wv->view_cam_valid ? wv->view_cam_x : (int32_t)g->cam_x;
        int32_t view_cam_y = wv->view_cam_valid ? wv->view_cam_y : (int32_t)g->cam_y;
        bool pointer_world = mx >= 0 && mx < c->w && my >= 0 && my < hud.gameplay_h &&
            tod_world_view_hud_hit(wv, g, c->w, c->h, mx, my) == TOD_WV_HUD_NONE;
        bool pointer_cast = pointer_world && ((clicks & 4u) ||
                            ((mouse->pointer_buttons & 4u) && hero->spell_cd == 0));
        if (pointer_cast || EDGE(E) ||
            (g->coop_players <= 1 && (pad_pressed & ACTION(GAME_SECONDARY)))) {
          cmd.cast_spell = true;
          if (pointer_cast) {
            cmd.cast_target_x = view_cam_x + mx;
            cmd.cast_target_y = view_cam_y + my;
            int64_t best = 28 * 28 + 1;
            int32_t snap_x = cmd.cast_target_x, snap_y = cmd.cast_target_y;
            for (size_t i = 0; i < g->actor_count; ++i) {
              const tod_game_actor *a = &g->actors[i];
              if (!a->active || !a->alive || !a->hostile) continue;
              int64_t dx = (int64_t)px(a->x) - cmd.cast_target_x;
              int64_t dy = (int64_t)px(a->y) - cmd.cast_target_y;
              if (dx >= -28 && dx <= 28 && dy >= -28 && dy <= 28 && dx * dx + dy * dy < best) {
                best = dx * dx + dy * dy;
                snap_x = px(a->x); snap_y = px(a->y);
              }
            }
            if (best <= 28 * 28) { cmd.cast_target_x = snap_x; cmd.cast_target_y = snap_y; }
          } else if (hero->target_actor >= 0 && hero->target_actor < TOD_GAME_MAX_ACTORS && g->actors[hero->target_actor].active && g->actors[hero->target_actor].alive) {
            cmd.cast_target_x = (int32_t)(g->actors[hero->target_actor].x / 65536);
            cmd.cast_target_y = (int32_t)(g->actors[hero->target_actor].y / 65536);
          } else {
            static const int8_t dx[8] = {0, 1, 1, 1, 0, -1, -1, -1};
            static const int8_t dy[8] = {-1, -1, 0, 1, 1, 1, 0, -1};
            cmd.cast_target_x = (int32_t)(hero->x / 65536) + dx[hero->facing & 7u] * 100;
            cmd.cast_target_y = (int32_t)(hero->y / 65536) + dy[hero->facing & 7u] * 100;
          }
        }
        if (left && !hud_consumed && !modal_consumed) {
          cmd.click_world = mx >= 0 && mx < c->w && my >= 0 && my < hud.gameplay_h;
          cmd.click_world_x = view_cam_x + mx;
          cmd.click_world_y = view_cam_y + my;
          if (cmd.click_world && (mouse->pointer_buttons & 1u)) {
            lmb_world_held = true; lmb_last_x = mx; lmb_last_y = my; lmb_steer_cd = 4;
          }
        } else if (lmb_world_held && (mouse->pointer_buttons & 1u) && pointer_world) {
          if (lmb_steer_cd) --lmb_steer_cd;
          if (!lmb_steer_cd || llabs((int64_t)mx - lmb_last_x) + llabs((int64_t)my - lmb_last_y) >= 12) {
            cmd.click_world = true; cmd.click_world_x = view_cam_x + mx;
            cmd.click_world_y = view_cam_y + my;
            lmb_steer_cd = 4; lmb_last_x = mx; lmb_last_y = my;
          }
        }
        if (cmd.attack_pressed && hero->attack_cd) { cmd.attack_pressed = false; atk_buf_ticks = 4; }
        else if (cmd.attack_pressed) atk_buf_ticks = 0;
        else if (atk_buf_ticks) {
          if (!hero->attack_cd) { cmd.attack_pressed = true; atk_buf_ticks = 0; }
          else --atk_buf_ticks;
        }
        if (cmd.cast_spell && hero->spell_cd) {
          cmd.cast_spell = false; cast_buf_ticks = 4;
          cast_buf_wx = cmd.cast_target_x; cast_buf_wy = cmd.cast_target_y;
        } else if (cmd.cast_spell) cast_buf_ticks = 0;
        else if (cast_buf_ticks) {
          if (!hero->spell_cd) {
            cmd.cast_spell = true; cmd.cast_target_x = cast_buf_wx; cmd.cast_target_y = cast_buf_wy;
            cast_buf_ticks = 0;
          } else --cast_buf_ticks;
        }
      }
#undef ACTION
#undef EDGE
finish_input:
      if (!(mouse->pointer_buttons & 1u) || modal_open(wv) || options_tick || wv->show_title || wv->playing_movie)
        lmb_world_held = false;
      if (modal_open(wv) || options_tick || wv->show_title || wv->playing_movie)
        atk_buf_ticks = cast_buf_ticks = 0;
      if (wv->show_title || wv->playing_movie)
        tod_input_set_context(&input, TOD_CTX_MENU);
      else if (!modal_open(wv))
        tod_input_set_context(&input, TOD_CTX_GAMEPLAY);
      memcpy(prev_keys, input.key_held, sizeof prev_keys);
      prev_mouse = mouse->pointer_buttons;
      prev_lalt = lalt;
      tod_input_new_frame(&input);
      if (options_tick || wv->show_title || wv->playing_movie)
        continue;
      bool req_stash = !g->hardcore_dead &&
                       (cmd.stash_transfer_idx > 0 || cmd.inv_to_stash_idx > 0);
      if (req_stash && (!p.has_profile || !p.profile_dir)) {
        cmd.stash_transfer_idx = 0;
        cmd.inv_to_stash_idx = 0;
        tod_game_push_msg(g, "Shared Vault requires --profile-dir");
      } else if (req_stash && (!quick_saved || p.fresh_clan_unsaved)) {
        async_saver_flush(&saver);
        int saved = save_checkpoint(&p, quick, &quick_saved);
        if (saved == -2) {
          rc = 1;
          goto done;
        }
        if (saved != 0) {
          cmd.stash_transfer_idx = 0;
          cmd.inv_to_stash_idx = 0;
        }
      }
      bool vault_transfer = p.has_profile && !g->hardcore_dead &&
                            (cmd.stash_transfer_idx > 0 || cmd.inv_to_stash_idx > 0);
      tod_game_item prev_inv[TOD_GAME_INV_MAX];
      uint64_t prev_vseq = g->vault_seq;
      if (vault_transfer)
        memcpy(prev_inv, g->inv, sizeof prev_inv);
      uint32_t transitions = g->transitions;
      tod_world_view_float_tick(wv, g);
      tod_world_view_capture_prev(wv, g);
      uint32_t prev_kills = g->kills;
      int hero_idx = g->active_hero;
      int32_t prev_hp = g->party[hero_idx].hp, prev_level = g->party[hero_idx].level;
      tod_game_tick(g, &cmd);
      const tod_game_hero *feedback_hero = &g->party[hero_idx];
      if (g->kills > prev_kills) tod_platform_rumble(0, 18000, 12000, 70);
      if (feedback_hero->level > prev_level) tod_platform_rumble(0, 30000, 22000, 140);
      if ((int64_t)feedback_hero->hp < (int64_t)prev_hp - feedback_hero->max_hp / 6)
        tod_platform_rumble(0, 26000, 10000, 90);
      if (g->transitions != transitions) atk_buf_ticks = cast_buf_ticks = 0;
      tod_world_view_float_tick(wv, g);
      tod_audio_tick_ambient(&p.audio, g);
      tod_audio_consume_game_events(&p.audio, g);
      if (strcmp(p.audio_music_level, g->level_name) != 0) {
        tod_audio_apply_level_reverb(&p.audio, g->level_name, opts->audio_reverb);
        tod_audio_play_level_music(&p.audio, &g->world_ini, g->level_name);
        snprintf(p.audio_music_level, sizeof p.audio_music_level, "%s", g->level_name);
      }
      if (vault_transfer && p.profile_dir && g->vault_seq != prev_vault_seq) {
        async_saver_flush(&saver);
        if (persist_vault_transfer(&p, quick, prev_inv, prev_vseq) == -2) {
          rc = 1;
          goto done;
        }
        prev_vault_seq = g->vault_seq;
      }
      if (p.has_profile && p.profile_dir && g->hardcore_dead && !prev_hc_dead) {
        p.fresh_clan_unsaved = false;
        if (commit_profile(&p) != 0) {
          tod_log(TOD_LOG_ERROR, "Fatal: could not persist Hardcore Fallen Ledger");
          rc = 1;
          goto done;
        }
        prev_hc_dead = true;
      }
      if (g->hardcore_ledger_error) {
        tod_log(TOD_LOG_ERROR, "Fatal: Hardcore Fallen Ledger full");
        rc = 1;
        goto done;
      }
      if (autosave && !g->hardcore_dead && !(g->endgame_enabled && g->hardcore_enabled)) {
        autosave_pending |= g->transitions != transitions;
        if (autosave_ticks < autosave_interval)
          ++autosave_ticks;
        if ((autosave_pending || autosave_ticks == autosave_interval) && !modal_open(wv)) {
          autosave_pending = false;
          if (autosave_ticks == autosave_interval)
            autosave_ticks = 0;
          if (!g->endgame_enabled && !g->hardcore_enabled && autosave_saved && saver.thread && strlen(autosave) < sizeof saver.path) {
            uint8_t *buf = NULL; size_t len = 0;
            if (tod_game_save_encode(g, &buf, &len) == 0)
              async_saver_enqueue(&saver, autosave, buf, len);
            else
              tod_game_push_msg(g, "Save failed");
          } else {
            async_saver_flush(&saver);
            if (save_checkpoint(&p, autosave, &autosave_saved) == -2) goto done;
          }
        }
      }
    }
    wv->opt_state.prompts_mode = opts->prompts_mode;
    wv->prompt_state.connected_pads = 0;
    for (int i = 0; i < TOD_PADS; ++i)
      wv->prompt_state.connected_pads += input.pads[i].present != 0;
    for (int seat = 0; seat < TOD_SEATS; ++seat)
      wv->prompt_state.seat_owner[seat] = (int8_t)tod_input_seat_owner(&input, seat);
    float alpha = tc->dt_ns ? (float)tc->accumulator_ns / (float)tc->dt_ns : 1.0f;
    tod_world_view_set_interp(wv, (wv->show_title || wv->playing_movie || wv->show_options) ? 1.0f : alpha);
    tod_world_view_render(wv, c, g);
    if (screenshot)
      tod_game_push_msg(g, save_screenshot(c) ? "Screenshot saved" : "Screenshot failed");
    if (tod_presenter_present_rgba(&p.pres, c->rgba, c->w, c->h, c->stride))
      goto done;
    if (focus_pause) tod_sleep_ms(30);
    if (!opts->vsync || opts->fps_cap > 0 || p.pres.active == TOD_RDRV_SW) {
      uint64_t target_ns = UINT64_C(1000000000) /
          (unsigned)(opts->fps_cap > 0 ? opts->fps_cap : (opts->vsync ? 60 : 120));
      uint64_t deadline = frame_start + target_ns;
      uint64_t current;
      while ((current = tod_now_ns()) < deadline) {
        uint64_t remaining = deadline - current;
        if (remaining > UINT64_C(2000000))
          tod_sleep_ms((uint32_t)((remaining - UINT64_C(1000000)) / UINT64_C(1000000)));
        else
          SDL_Delay(0);
      }
    }
  }
  rc = 0;
done:
  async_saver_shutdown(&saver);
  tod_bink_audio_close(movie_audio_job);
  tod_bink_player_close(movie);
  free(movie_pixels);
  tod_window_set_cursor_visible(true);
  if (play_shutdown(&p) != 0) rc = 1;
  if (rc) tod_log(TOD_LOG_ERROR, "playable mode failed");
  return rc;
}

static int parse_clamped(const char *arg, int min, int max)
{
  long n = strtol(arg, NULL, 10);
  return n < min ? min : n > max ? max : (int)n;
}

int main(int argc, char **argv)
{
  const char *settings_path = "settings.ini";
  const char *gamedir_override = NULL;
  const char *save_path = NULL, *load_path = NULL;
  long run_ticks = -1;
  long replay_ticks = -1;
  long smoke_ticks = -1;
  long bench_fps = 0;
  unsigned long long replay_seed = 1; /* stable default: --replay alone is a gate */
  launch_opts opts = {.coop_players = 1, .display = TOD_DISP_SHARP2X, .scale = 1,
                      .difficulty = TOD_DIFF_BASE, .start_depth = 1,
                      .audio_master = 80, .audio_music = 70, .audio_sfx = 90,
                      .audio_reverb = TOD_AUDIO_REVERB_MODE_AUTO};
  bool has_endgame_seed = false, no_vsync = false, no_bloom = false, continue_game = false;
  bool classic_cli = false;
  int fps_cap_override = -1;
  launch_opts overrides = {.display = TOD_DISP_COUNT, .fullscreen = -1};
  bool has_difficulty_override = false;
  uint32_t tick_hz = TOD_TICK_HZ_PROVISIONAL;
  tod_settings settings;
  tod_tickclock tc;
  int i;

  for (i = 1; i < argc; i++) {
    if (strcmp(argv[i], "--ticks") == 0 && i + 1 < argc) {
      run_ticks = strtol(argv[++i], NULL, 10);
      if (run_ticks < 0)
        run_ticks = 0;
    } else if (strcmp(argv[i], "--bench-fps") == 0 && i + 1 < argc) {
      char *end;
      errno = 0;
      bench_fps = strtol(argv[++i], &end, 10);
      if (errno || *end || end == argv[i] || bench_fps <= 0) {
        tod_log(TOD_LOG_ERROR, "--bench-fps requires a positive frame count");
        return 2;
      }
    } else if (strcmp(argv[i], "--replay") == 0 && i + 1 < argc) {
      replay_ticks = strtol(argv[++i], NULL, 10);
      if (replay_ticks < 0)
        replay_ticks = 0;
    } else if (strcmp(argv[i], "--seed") == 0 && i + 1 < argc) {
      replay_seed = strtoull(argv[++i], NULL, 0);
    } else if (strcmp(argv[i], "--settings") == 0 && i + 1 < argc) {
      settings_path = argv[++i];
    } else if (strcmp(argv[i], "--gamedir") == 0 && i + 1 < argc) {
      gamedir_override = argv[++i];
    } else if (strcmp(argv[i], "--patch3") == 0 && i + 1 < argc) {
      overrides.patch3 = argv[++i];
    } else if (strcmp(argv[i], "--coop") == 0 && i + 1 < argc) {
      overrides.coop_players = parse_clamped(argv[++i], 1, 4);
    } else if (strcmp(argv[i], "--difficulty") == 0 && i + 1 < argc) {
      if (!tod_difficulty_parse(argv[++i], &overrides.difficulty)) {
        tod_log(TOD_LOG_ERROR, "invalid difficulty: %s", argv[i]);
        return 2;
      }
      has_difficulty_override = true;
    } else if (strcmp(argv[i], "--mod-dir") == 0 && i + 1 < argc) {
      overrides.mod_dir = argv[++i];
    } else if (strcmp(argv[i], "--endgame") == 0) {
      overrides.endgame = true;
    } else if (strcmp(argv[i], "--endgame-seed") == 0 && i + 1 < argc) {
      opts.endgame_seed = strtoull(argv[++i], NULL, 0);
      has_endgame_seed = true;
    } else if (strcmp(argv[i], "--depth") == 0 && i + 1 < argc) {
      const char *arg = argv[++i];
      while (*arg == ' ' || *arg == '\t' || *arg == '\n' ||
             *arg == '\r' || *arg == '\f' || *arg == '\v')
        ++arg;
      unsigned long depth = *arg == '-' ? 0 : strtoul(arg, NULL, 10);
      opts.start_depth = depth < 1 ? 1 : depth > UINT32_MAX ? UINT32_MAX : (uint32_t)depth;
    } else if (strcmp(argv[i], "--hardcore") == 0) {
      overrides.hardcore = true;
    } else if (strcmp(argv[i], "--profile-dir") == 0 && i + 1 < argc) {
      overrides.profile_dir = argv[++i];
    } else if (strcmp(argv[i], "--width") == 0 && i + 1 < argc) {
      overrides.width = parse_clamped(argv[++i], 320, 4096);
    } else if (strcmp(argv[i], "--height") == 0 && i + 1 < argc) {
      overrides.height = parse_clamped(argv[++i], 240, 4096);
    } else if (strcmp(argv[i], "--display") == 0) {
      if (i + 1 == argc) {
        tod_log(TOD_LOG_ERROR, "--display requires a mode");
        return 2;
      }
      if (!tod_display_mode_parse(argv[++i], &overrides.display)) {
        tod_log(TOD_LOG_ERROR, "invalid display mode: %s", argv[i]);
        return 2;
      }
    } else if (strcmp(argv[i], "--classic") == 0) {
      classic_cli = true;
    } else if (strcmp(argv[i], "--scale") == 0 && i + 1 < argc) {
      overrides.scale = parse_clamped(argv[++i], 1, 8);
    } else if (strcmp(argv[i], "--no-vsync") == 0) {
      no_vsync = true;
    } else if (strcmp(argv[i], "--fps-cap") == 0 && i + 1 < argc) {
      fps_cap_override = parse_clamped(argv[++i], 0, 360);
    } else if (strcmp(argv[i], "--no-bloom") == 0) {
      no_bloom = true;
    } else if (strcmp(argv[i], "--mute") == 0) {
      overrides.audio_mute = true;
    } else if (strcmp(argv[i], "--no-audio") == 0) {
      overrides.no_audio = true;
    } else if (strcmp(argv[i], "--fullscreen") == 0) {
      overrides.fullscreen = 1;
    } else if (strcmp(argv[i], "--windowed") == 0) {
      overrides.fullscreen = 0;
    } else if (strcmp(argv[i], "--level") == 0 && i + 1 < argc) {
      overrides.start_level = argv[++i];
    } else if (strcmp(argv[i], "--save") == 0 && i + 1 < argc) {
      save_path = argv[++i];
    } else if (strcmp(argv[i], "--load") == 0 && i + 1 < argc) {
      load_path = argv[++i];
    } else if (strcmp(argv[i], "--skip-title") == 0) {
      opts.skip_title = true;
    } else if (strcmp(argv[i], "--import-orig-save") == 0 && i + 1 < argc) {
      opts.import_orig_save = argv[++i];
    } else if (strcmp(argv[i], "--continue") == 0) {
      continue_game = true;
    } else if (strcmp(argv[i], "--smoke-play") == 0 && i + 1 < argc) {
      smoke_ticks = strtol(argv[++i], NULL, 10);
      if (smoke_ticks < 0)
        smoke_ticks = 0;
    } else if (strcmp(argv[i], "--log-level") == 0 && i + 1 < argc) {
      tod_log_set_level(parse_level(argv[++i]));
    } else if (strcmp(argv[i], "--version") == 0) {
      printf("todport %s\n", tod_version());
      return 0;
    } else {
      usage(argv[0]);
      return strcmp(argv[i], "--help") == 0 ? 0 : 2;
    }
  }

  tod_settings_init(&settings);
  if (tod_settings_load(&settings, settings_path) == 0)
    tod_log(TOD_LOG_INFO, "settings: %zu entries from %s", settings.count,
            settings_path);
  else
    tod_log(TOD_LOG_WARN, "settings: %s unreadable — using defaults",
            settings_path);
  /* The settings store stays live through the playable and smoke loops. */
  apply_settings(&settings, &opts, &tick_hz);
  if (fps_cap_override >= 0) opts.fps_cap = fps_cap_override;
  if (no_bloom) opts.bloom = false;
  if (overrides.audio_mute) opts.audio_mute = true;
  opts.no_audio = overrides.no_audio;
  const char *gamedir = apply_game_settings(&settings, settings_path, &opts);
  if (gamedir_override)
    gamedir = gamedir_override;
  if (overrides.patch3)
    opts.patch3 = overrides.patch3;
  if (overrides.mod_dir)
    opts.mod_dir = overrides.mod_dir;
  if (overrides.profile_dir)
    opts.profile_dir = overrides.profile_dir;
  if (overrides.start_level)
    opts.start_level = overrides.start_level;
  if (has_difficulty_override)
    opts.difficulty = overrides.difficulty;
  if (overrides.coop_players)
    opts.coop_players = overrides.coop_players;
  opts.endgame = opts.endgame || overrides.endgame;
  opts.hardcore = opts.hardcore || overrides.hardcore;
  if (overrides.width)
    opts.width = overrides.width;
  if (overrides.height)
    opts.height = overrides.height;
  if (overrides.display != TOD_DISP_COUNT)
    opts.display = overrides.display;
  if (classic_cli) {
    /* Keep opts.bloom intact; lines 559/1330 suppress bloom while !opts.enhanced. */
    opts.enhanced = false;
    if (overrides.display == TOD_DISP_COUNT) opts.display = TOD_DISP_SHARP;
  }
  if (overrides.scale)
    opts.scale = overrides.scale;
  if (overrides.fullscreen >= 0)
    opts.fullscreen = overrides.fullscreen;
  if (!has_endgame_seed)
    opts.endgame_seed = replay_seed;

  if (opts.import_orig_save) {
    tod_vfs *vfs = NULL;
    tod_game *game = calloc(1, sizeof *game);
    tod_orig_save_report report = {0};
    uint8_t *buf = NULL; size_t len = 0;
    int result = 1;
    if (!game) return 1;
    if (gamedir && *gamedir) {
      if (tod_vfs_init(&vfs) != TOD_VFS_OK || mount_gamedir(vfs, gamedir, &opts) ||
          tod_game_init_vfs(game, vfs, TOD_START_LEVEL, replay_seed, opts.width, opts.height)) goto import_done;
    } else tod_game_init_synthetic(game, replay_seed, opts.width, opts.height);
    if (!tod_orig_save_import_file(opts.import_orig_save, game, &report)) {
      tod_log(TOD_LOG_ERROR, "original save import failed: %s", report.summary);
      goto import_done;
    }
    tod_log(TOD_LOG_INFO, "%s", report.summary);
    if (report.unsupported_sections != 0)
      tod_log(TOD_LOG_WARN, "original save import unmapped sections mask=0x%x", report.unsupported_sections);
    if (tod_game_save_encode(game, &buf, &len) == 0 &&
        tod_platform_write_atomic(save_path ? save_path : "todport_imported.todsav", buf, len) == 0) result = 0;
import_done:
    free(buf); tod_game_shutdown(game); free(game); tod_vfs_shutdown(vfs);
    return result;
  }

  tod_tickclock_init(&tc, tick_hz, 5);

  if (replay_ticks >= 0) {
    /* L0-5 determinism gate: the seed fixes both the world RNG stream and
     * the input script, so identical (N, seed) arguments must print the
     * identical digest on every architecture — the L0-7 board gate
     * string-matches this line against the x86_64 run */
    tod_sim_state sim;
    tod_sim_script script;
    tod_sim_input in;
    long li;

    tod_sim_init(&sim, replay_seed);
    tod_sim_script_init(&script, replay_seed);
    for (li = 0; li < replay_ticks; li++) {
      tod_sim_script_next(&script, &in);
      tod_sim_tick(&sim, &in);
    }
    printf("replay: %ld ticks seed=%llu digest=0x%016llx\n", replay_ticks,
           replay_seed, (unsigned long long)tod_sim_digest(&sim));
    return 0;
  }

  if (run_ticks >= 0) {
    /* headless board-smoke path: exact tick count, no window, no wall
     * clock — deterministic by construction (L0-5 adds state hashing) */
    long li;
    for (li = 0; li < run_ticks; li++)
      tc.total_ticks++; /* sim tick stub */
    printf("headless: %llu ticks @ %u Hz (dt=%llu ns)\n",
           (unsigned long long)tc.total_ticks, tick_hz,
           (unsigned long long)tc.dt_ns);
    return 0;
  }

  tod_rdrv rdrv = parse_driver(tod_settings_get(&settings, "video.driver", "auto"));
  if (bench_fps > 0) {
    if (!gamedir || !*gamedir) {
      tod_log(TOD_LOG_ERROR, "bench-fps: game directory required");
      return 2;
    }
    return run_bench_fps(gamedir, &opts, replay_seed, rdrv, bench_fps);
  }
  if (smoke_ticks >= 0) {
    if (save_path && *save_path) {
      tod_log(TOD_LOG_ERROR,
              "--smoke-play uses a private temporary save directory and does not accept --save");
      return 2;
    }
    if (!gamedir || !*gamedir) {
      tod_log(TOD_LOG_ERROR, "--smoke-play requires --gamedir or settings game.dir");
      return 2;
    }
    /* Smoke reads the window output directly into the canvas at 1:1. */
    opts.fullscreen = 0;
    opts.display = TOD_DISP_SHARP2X;
    opts.scale = 1;
    return run_smoke_play(gamedir, &opts, replay_seed, rdrv, smoke_ticks);
  }
  opts.vsync = opts.vsync && !no_vsync;
  tod_presenter_want_vsync(opts.vsync);
  if (gamedir && *gamedir) {
    bool explicit_save = save_path && *save_path;
    const char *quick = explicit_save ? save_path
                        : (load_path && *load_path) ? load_path : TOD_QUICKSAVE;
    const char *basename = save_basename(quick);
    size_t dir_len = (size_t)(basename - quick);
    char *slot_quick = NULL;
    size_t prefix_len = sizeof TOD_SLOT_PREFIX - 1;
    if (!explicit_save && strncmp(basename, TOD_SLOT_PREFIX, prefix_len) == 0 &&
        basename[prefix_len] >= '1' && basename[prefix_len] < '1' + TOD_WV_SAVE_SLOTS &&
        strcmp(basename + prefix_len + 1, TOD_SAVE_EXT) == 0) {
      slot_quick = malloc(dir_len + sizeof TOD_QUICKSAVE);
      if (!slot_quick) {
        tod_log(TOD_LOG_ERROR, "could not derive quick-save path beside %s", quick);
        return 2;
      }
      memcpy(slot_quick, quick, dir_len);
      memcpy(slot_quick + dir_len, TOD_QUICKSAVE, sizeof TOD_QUICKSAVE);
      quick = slot_quick;
      basename = quick + dir_len;
    }
    char *autosave = NULL;
    if (strcmp(basename, TOD_AUTOSAVE) != 0) {
      autosave = malloc(dir_len + sizeof TOD_AUTOSAVE);
      if (autosave) {
        memcpy(autosave, quick, dir_len);
        memcpy(autosave + dir_len, TOD_AUTOSAVE, sizeof TOD_AUTOSAVE);
      }
    }
    if (!autosave)
      tod_log(TOD_LOG_DEBUG, "autosave: could not derive a separate path beside %s", quick);
    struct stat st;
    if (continue_game && !load_path && autosave && !(opts.endgame && opts.hardcore) &&
        stat(autosave, &st) == 0 &&
#ifdef _WIN32
        (st.st_mode & _S_IFMT) == _S_IFREG)
#else
        S_ISREG(st.st_mode))
#endif
      load_path = autosave;
    opts.skip_title |= continue_game;
    int rc = run_playable(gamedir, &opts, load_path, quick, autosave, replay_seed,
                          rdrv, tick_hz, settings_path, &settings, &tc);
    free(autosave);
    free(slot_quick);
    return rc;
  }

  {
    tod_window win;
    tod_presenter pres;
    tod_scene scene;
    tod_input input;
    uint64_t last;
    int quit = 0;

    if (tod_window_init(&win, opts.width, opts.height, opts.fullscreen) != 0)
      return 1;
    tod_window_set_fullscreen_mode(&win, opts.fullscreen_exclusive);
    if (opts.fullscreen) tod_window_set_fullscreen(&win, true);
    if (tod_presenter_init(&pres, &win, rdrv) != 0) {
      tod_window_shutdown(&win);
      return 1;
    }
    /* L0-4: mouse+KB reference (seat 0), pad hotplug/seat adoption, touch
     * menu-only; the gameplay context is the L0 default — menus flip it when
     * the UI slices land. Bindings ride the settings store. */
    tod_input_init(&input);
    tod_input_load_bindings(&input, &settings);
    tod_input_set_viewport(&input, win.width, win.height);
    /* placeholder content until real scenes arrive (sprite slice, L2): the
     * deterministic L0-3 gate pattern, so every present exercises the same
     * bit-exact path the render gate asserts */
    tod_scene_test_pattern(&scene, opts.width, opts.height);
    tod_log(TOD_LOG_INFO, "loop start: %u Hz fixed tick, catch-up clamp %u",
            tick_hz, tc.max_catchup);
    last = tod_now_ns();
    while (!quit) {
      uint64_t now, frame_ns;
      uint32_t due, t;

      quit = tod_window_pump_events();
      tod_input_pump(&input);
      now = tod_now_ns();
      frame_ns = now - last;
      last = now;
      due = tod_tickclock_advance(&tc, frame_ns);
      for (t = 0; t < due; t++)
        ; /* sim tick stub — L0-5 hashes state here */
      tod_presenter_present(&pres, &scene);
      tod_input_new_frame(&input); /* edges consumed; clear for next frame */
      if (due == 0)
        tod_sleep_ms(1); /* spare frame budget: yield until next tick */
    }
    tod_presenter_shutdown(&pres);
    tod_window_shutdown(&win);
    tod_log(TOD_LOG_INFO, "loop exit after %llu ticks",
            (unsigned long long)tc.total_ticks);
  }
  return 0;
}
