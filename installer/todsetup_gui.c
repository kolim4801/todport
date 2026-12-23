/* SPDX-License-Identifier: GPL-3.0-or-later */
#if !defined(__APPLE__)
#define _POSIX_C_SOURCE 200809L
#endif
#ifdef __APPLE__
#ifndef _DARWIN_C_SOURCE
#define _DARWIN_C_SOURCE
#endif
#endif
#include "todsetup.h"
#include "render/canvas.h"

#include <SDL.h>
#include <errno.h>
#include <pthread.h>
#include <spawn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

extern char **environ;

#define W 640
#define H 470
#define PATH_CAP 4096

typedef struct {
  pthread_mutex_t mutex;
  char game[PATH_CAP], dest[PATH_CAP], package[PATH_CAP];
  char current[PATH_CAP], error[512];
  const char *display, *difficulty;
  double fraction;
  int fullscreen, coop, mods, done, result;
} install_job;

static const char *display_labels[] = {"Sharp 2x", "Linear", "CRT", "Pixel"};
static const char *display_values[] = {"sharp2x", "linear", "crt", "sharp"};
static const char *difficulty_labels[] = {"Easy", "Medium", "Hard", "Base"};
static const char *difficulty_values[] = {"easy", "medium", "hard", "base"};
static const char *mode_labels[] = {"Fullscreen", "Windowed"};
static const char *player_labels[] = {"1", "2", "3", "4"};

static void copy_text(char *dst, size_t cap, const char *src)
{
  if (cap) snprintf(dst, cap, "%s", src ? src : "");
}

static int regular_file(const char *dir, const char *suffix)
{
  char path[PATH_CAP];
  struct stat st;
  int n = snprintf(path, sizeof(path), "%s/%s", dir, suffix);
  return n >= 0 && (size_t)n < sizeof(path) && stat(path, &st) == 0 &&
         S_ISREG(st.st_mode);
}

static int valid_game(const char *dir)
{
  static const char *const prefixes[] = {"", "LotFiles/", "app/LotFiles/"};
  char suffix[64], normalized[PATH_CAP];
  int base = 0, load = 0;
  size_t i;
  if (todsetup_normalize_path(dir, normalized, sizeof(normalized)) != 0) return 0;
  for (i = 0; i < sizeof(prefixes) / sizeof(prefixes[0]); ++i) {
    snprintf(suffix, sizeof(suffix), "%sWorld.lot", prefixes[i]);
    if (regular_file(normalized, suffix)) return 1;
    snprintf(suffix, sizeof(suffix), "%sBase.lot", prefixes[i]);
    base |= regular_file(normalized, suffix);
    snprintf(suffix, sizeof(suffix), "%sLoadSequence.lot", prefixes[i]);
    load |= regular_file(normalized, suffix);
  }
  return base && load;
}

static void progress(void *ud, const char *what, double fraction)
{
  install_job *job = ud;
  pthread_mutex_lock(&job->mutex);
  copy_text(job->current, sizeof(job->current), what);
  job->fraction = fraction < 0.0 ? 0.0 : fraction > 1.0 ? 1.0 : fraction;
  pthread_mutex_unlock(&job->mutex);
}

static void *install_worker(void *arg)
{
  install_job *job = arg;
  todsetup_options options = {0};
  char error[sizeof(job->error)] = "";
  int result;
  options.game_dir = job->game;
  options.dest = job->dest;
  options.package = job->package;
  options.difficulty = job->difficulty;
  options.display = job->display;
  options.fullscreen = job->fullscreen;
  options.coop = job->coop;
  options.install_mods = job->mods;
  options.scale = 1;
  result = todsetup_run_install(&options, progress, job, error, sizeof(error));
  pthread_mutex_lock(&job->mutex);
  job->result = result;
  copy_text(job->error, sizeof(job->error), error);
  job->done = 1;
  pthread_mutex_unlock(&job->mutex);
  return NULL;
}

static void text(tod_canvas *c, const tod_font *f, int x, int y,
                 const char *s, int r, int g, int b, int scale)
{
  tod_font_draw_text(c, f, x, y, s, (uint8_t)r, (uint8_t)g, (uint8_t)b,
                     255, scale, false);
}

static void box(tod_canvas *c, int x, int y, int w, int h, int selected)
{
  tod_canvas_fill_rect(c, x, y, w, h, selected ? 60 : 32,
                       selected ? 76 : 35, selected ? 88 : 42, 255);
  tod_canvas_frame_rect(c, x, y, w, h, selected ? 180 : 100,
                        selected ? 200 : 105, selected ? 210 : 110, 255);
}

static int hit(int x, int y, int bx, int by, int bw, int bh)
{
  return x >= bx && x < bx + bw && y >= by && y < by + bh;
}

static void draw_field(tod_canvas *c, const tod_font *f, int y, const char *value,
                       int focus)
{
  const char *visible = value;
  box(c, 150, y, 470, 25, focus);
  while (*visible && tod_font_measure_text(f, visible, 1) > 454) ++visible;
  text(c, f, 157, y + 8, visible, 230, 230, 230, 1);
}

static void draw_group(tod_canvas *c, const tod_font *f, int y,
                       const char *label, const char *const *labels,
                       int count, int selected, int width, int disabled_prefix)
{
  int i;
  text(c, f, 20, y + 8, label, 220, 220, 220, 1);
  for (i = 0; i < count; ++i) {
    int x = 150 + i * (width + 6);
    box(c, x, y, width, 25, i == selected);
    text(c, f, x + 7, y + 8, labels[i], i < disabled_prefix ? 110 : 230,
         i < disabled_prefix ? 110 : 230, i < disabled_prefix ? 110 : 230, 1);
  }
}

static void append_input(char *dst, size_t cap, const char *input)
{
  size_t len = strlen(dst), n = strlen(input);
  if (n < cap - len) memcpy(dst + len, input, n + 1);
}

static void backspace(char *s)
{
  size_t n = strlen(s);
  if (!n) return;
  --n;
  while (n && ((unsigned char)s[n] & 0xc0) == 0x80) --n;
  s[n] = '\0';
}

int main(int argc, char **argv)
{
  SDL_Window *window = NULL;
  SDL_Renderer *renderer = NULL;
  SDL_Texture *texture = NULL;
  tod_canvas canvas = {0};
  tod_font font = {0};
  install_job job = {0};
  pthread_t thread;
  char game[PATH_CAP] = "", dest[PATH_CAP] = "", package[PATH_CAP] = "";
  char found[1][1024], current[PATH_CAP] = "", error[512] = "";
  const char *default_dest;
  int selftest = argc > 1 && strcmp(argv[1], "--selftest") == 0;
  int focus = 0, display = 0, difficulty = 0, mode = 0, players = 0, mods = 0;
  int valid, mods_available = 0;
  struct stat st;
  char mods_path[PATH_CAP];
  int running = 1, started = 0, thread_active = 0, retry = 0;
  int done = 0, result = 0, frames = 0, rc = 1;
  double fraction = 0.0;

  todsetup_set_argv0(argv[0]);
  if (pthread_mutex_init(&job.mutex, NULL) != 0) return 1;
  if (todsetup_find_game(found, 1) > 0) copy_text(game, sizeof(game), found[0]);
  valid = valid_game(game);
  default_dest = todsetup_default_install_dir();
  copy_text(dest, sizeof(dest), default_dest);
  const char *package_env = getenv("TODSETUP_PACKAGE");
  int package_result = package_env && *package_env
      ? snprintf(package, sizeof(package), "%s", package_env)
      : -1;
  if ((package_env && *package_env
       ? package_result < 0 || (size_t)package_result >= sizeof(package)
       : todsetup_default_package_dir(package, sizeof(package)) != 0))
    copy_text(error, sizeof(error), "Could not locate package directory");
  else if (todsetup_join(mods_path, sizeof(mods_path), package,
                         "mods/aklimovich-1.8") == 0 &&
           stat(mods_path, &st) == 0 && S_ISDIR(st.st_mode))
    mods = mods_available = 1;
  if (!mods) difficulty = 3;
  if (SDL_Init(SDL_INIT_VIDEO) != 0) goto cleanup;
  window = SDL_CreateWindow("Throne of Darkness Setup", SDL_WINDOWPOS_CENTERED,
                            SDL_WINDOWPOS_CENTERED, W, H, 0);
  if (!window) goto cleanup;
  renderer = SDL_CreateRenderer(window, -1, SDL_RENDERER_SOFTWARE);
  if (!renderer) goto cleanup;
  texture = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_RGBA32,
                              SDL_TEXTUREACCESS_STREAMING, W, H);
  if (!texture || tod_canvas_init(&canvas, W, H) != 0 ||
      tod_font_init_builtin(&font) != 0) goto cleanup;
  SDL_StartTextInput();
  while (running) {
    SDL_Event event;
    if (started) {
      pthread_mutex_lock(&job.mutex);
      fraction = job.fraction;
      copy_text(current, sizeof(current), job.current);
      done = job.done;
      result = job.result;
      if (done && result) copy_text(error, sizeof(error), job.error);
      pthread_mutex_unlock(&job.mutex);
      if (done && result && !*error) copy_text(error, sizeof(error), "Installation failed");
      if (done && thread_active) {
        pthread_join(thread, NULL);
        thread_active = 0;
        if (result) {
          started = 0;
          retry = 1;
        }
      }
    }
    while (SDL_PollEvent(&event)) {
      if (event.type == SDL_QUIT) running = 0;
      else if (event.type == SDL_DROPFILE) {
        if (!started) copy_text(game, sizeof(game), event.drop.file);
        SDL_free(event.drop.file);
      } else if (event.type == SDL_TEXTINPUT && !started) {
        if (focus == 1) append_input(game, sizeof(game), event.text.text);
        if (focus == 2) append_input(dest, sizeof(dest), event.text.text);
      } else if (event.type == SDL_KEYDOWN) {
        SDL_Keycode key = event.key.keysym.sym;
        if (key == SDLK_ESCAPE) running = 0;
        else if (!started && key == SDLK_BACKSPACE) {
          if (focus == 1) backspace(game);
          if (focus == 2) backspace(dest);
        } else if (key == SDLK_RETURN || key == SDLK_KP_ENTER) focus = 0;
      } else if (event.type == SDL_MOUSEBUTTONDOWN && event.button.button == SDL_BUTTON_LEFT) {
        int x = event.button.x, y = event.button.y, i;
        if (!started) {
          focus = hit(x, y, 150, 65, 470, 25) ? 1 :
                  hit(x, y, 150, 105, 470, 25) ? 2 : 0;
          for (i = 0; i < 4; ++i) {
            if (hit(x, y, 150 + i * 106, 155, 100, 25)) display = i;
            if ((mods || i == 3) && hit(x, y, 150 + i * 106, 190, 100, 25)) difficulty = i;
          }
          for (i = 0; i < 2; ++i)
            if (hit(x, y, 150 + i * 126, 225, 120, 25)) mode = i;
          for (i = 0; i < 4; ++i)
            if (hit(x, y, 150 + i * 106, 260, 100, 25)) players = i;
          if (mods_available && hit(x, y, 150, 295, 350, 25)) {
            mods = !mods;
            difficulty = mods ? 0 : 3;
          }
          if (hit(x, y, 20, 337, 130, 32) && valid_game(game) && *dest && *package &&
              todsetup_normalize_path(game, job.game, sizeof(job.game)) == 0 &&
              todsetup_normalize_path(dest, job.dest, sizeof(job.dest)) == 0) {
            if (!mods) difficulty = 3;
            job.current[0] = '\0';
            job.error[0] = '\0';
            job.fraction = 0.0;
            job.done = job.result = 0;
            current[0] = '\0';
            fraction = 0.0;
            done = result = 0;
            copy_text(job.package, sizeof(job.package), package);
            job.display = display_values[display];
            job.difficulty = difficulty_values[difficulty];
            job.fullscreen = mode == 0;
            job.coop = players + 1;
            job.mods = mods;
            error[0] = '\0';
            if (pthread_create(&thread, NULL, install_worker, &job) == 0)
              started = thread_active = 1;
            else {
              retry = 1;
              copy_text(error, sizeof(error), "Could not start installation thread");
            }
          }
        } else if (done && !result && hit(x, y, 20, 337, 130, 32)) {
          char normalized[PATH_CAP], launcher[PATH_CAP];
          int spawn_error;
          if (todsetup_normalize_path(job.dest, normalized, sizeof(normalized)) != 0)
            spawn_error = errno;
          else {
            int n = snprintf(launcher, sizeof(launcher), "%s/todport.sh", normalized);
            if (n < 0 || (size_t)n >= sizeof(launcher)) spawn_error = ENAMETOOLONG;
            else {
              pid_t pid;
              char *const argv[] = {launcher, NULL};
              spawn_error = posix_spawn(&pid, launcher, NULL, NULL, argv, environ);
            }
          }
          if (!spawn_error) running = 0;
          else snprintf(error, sizeof(error), "could not start the game: %s", strerror(spawn_error));
        }
      }
    }
    valid = valid_game(game);
    tod_canvas_clear(&canvas, 18, 20, 25, 255);
    text(&canvas, &font, 20, 20, "THRONE OF DARKNESS SETUP", 235, 220, 180, 2);
    text(&canvas, &font, 20, 73, "Game folder:", 220, 220, 220, 1);
    draw_field(&canvas, &font, 65, game, focus == 1);
    text(&canvas, &font, 150, 92, valid ? "Found" : "Not found", valid ? 90 : 240,
         valid ? 220 : 80, 90, 1);
    text(&canvas, &font, 20, 113, "Install folder:", 220, 220, 220, 1);
    draw_field(&canvas, &font, 105, dest, focus == 2);
    draw_group(&canvas, &font, 155, "Display", display_labels, 4, display, 100, 0);
    draw_group(&canvas, &font, 190, "Difficulty", difficulty_labels, 4, difficulty, 100,
               mods ? 0 : 3);
    draw_group(&canvas, &font, 225, "Mode", mode_labels, 2, mode, 120, 0);
    draw_group(&canvas, &font, 260, "Players", player_labels, 4, players, 100, 0);
    box(&canvas, 150, 298, 16, 16, mods);
    if (mods) text(&canvas, &font, 154, 301, "X", 240, 240, 240, 1);
    text(&canvas, &font, 174, 302,
         mods_available ? "Install offline mods" : "Install offline mods (not in this package)",
         mods_available ? 220 : 110, mods_available ? 220 : 110,
         mods_available ? 220 : 110, 1);
    box(&canvas, 20, 337, 130, 32, (!started && valid && *dest && *package) || (done && !result));
    text(&canvas, &font, 38, 348, started && done && !result ? "PLAY" : retry ? "RETRY" : "INSTALL",
         (!started && !valid) || (started && !done) ? 110 : 240, 220, 200, 1);
    box(&canvas, 170, 337, 450, 20, 0);
    if (fraction > 0.0)
      tod_canvas_fill_rect(&canvas, 172, 339, (int)(446 * fraction), 16, 90, 160, 100, 255);
    if (done && !result) copy_text(current, sizeof(current), "Installation complete");
    while (*current && tod_font_measure_text(&font, current, 1) > 590)
      memmove(current, current + 1, strlen(current));
    text(&canvas, &font, 20, 385, current, 210, 210, 210, 1);
    text(&canvas, &font, 20, 415, error, 245, 90, 90, 1);
    SDL_UpdateTexture(texture, NULL, canvas.rgba, (int)canvas.stride);
    SDL_RenderClear(renderer);
    SDL_RenderCopy(renderer, texture, NULL, NULL);
    SDL_RenderPresent(renderer);
    if (selftest && ++frames >= 3) running = 0;
    if (!selftest) SDL_Delay(16);
  }
  rc = 0;
cleanup:
  if (thread_active) pthread_join(thread, NULL);
  SDL_StopTextInput();
  tod_font_free(&font);
  tod_canvas_free(&canvas);
  SDL_DestroyTexture(texture);
  SDL_DestroyRenderer(renderer);
  SDL_DestroyWindow(window);
  SDL_Quit();
  pthread_mutex_destroy(&job.mutex);
  return rc;
}
