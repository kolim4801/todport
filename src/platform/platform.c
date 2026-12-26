/* SPDX-License-Identifier: GPL-3.0-or-later */
/* platform (L0-2): logging, monotonic clock/sleep adapters, settings INI
 * reader and the SDL2 window. Audio devices and XDG path helpers arrive
 * with their slices (L4 / storage plan). */
#if !defined(_WIN32) && !defined(__APPLE__) && !defined(__FreeBSD__) && \
      !defined(__OpenBSD__) && !defined(__NetBSD__)
#define _POSIX_C_SOURCE 200809L
#endif

#include "platform/platform.h"

#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
#ifndef _WIN32
#include <errno.h>
#include <time.h>
#endif

#if defined(TOD_HAVE_C11_THREADS)
#include <threads.h>
#elif defined(TOD_HAVE_PTHREAD)
#include <pthread.h>
#elif defined(TOD_HAVE_WIN32_THREADS)
#include <windows.h>
#else
#error "Configure requires C11 <threads.h>, POSIX pthreads or Win32 threads"
#endif

#include <SDL.h>

const char *tod_platform_component(void)
{
  return "platform";
}

struct tod_mutex {
#if defined(TOD_HAVE_C11_THREADS)
  mtx_t native;
#elif defined(TOD_HAVE_PTHREAD)
  pthread_mutex_t native;
#else
  SRWLOCK native;
#endif
};

tod_mutex *tod_mutex_create(void)
{
  tod_mutex *m = malloc(sizeof(*m));
  if (!m)
    return NULL;
#if defined(TOD_HAVE_C11_THREADS)
  bool initialized = mtx_init(&m->native, mtx_plain) == thrd_success;
#elif defined(TOD_HAVE_PTHREAD)
  bool initialized = pthread_mutex_init(&m->native, NULL) == 0;
#else
  InitializeSRWLock(&m->native);
  bool initialized = true;
#endif
  if (!initialized) {
    free(m);
    return NULL;
  }
  return m;
}

void tod_mutex_destroy(tod_mutex *m)
{
  if (!m)
    return;
#if defined(TOD_HAVE_C11_THREADS)
  mtx_destroy(&m->native);
#elif defined(TOD_HAVE_PTHREAD)
  pthread_mutex_destroy(&m->native);
#endif
  free(m);
}

bool tod_mutex_lock(tod_mutex *m)
{
#if defined(TOD_HAVE_C11_THREADS)
  return mtx_lock(&m->native) == thrd_success;
#elif defined(TOD_HAVE_PTHREAD)
  return pthread_mutex_lock(&m->native) == 0;
#else
  AcquireSRWLockExclusive(&m->native);
  return true;
#endif
}

void tod_mutex_unlock(tod_mutex *m)
{
#if defined(TOD_HAVE_C11_THREADS)
  mtx_unlock(&m->native);
#elif defined(TOD_HAVE_PTHREAD)
  pthread_mutex_unlock(&m->native);
#else
  ReleaseSRWLockExclusive(&m->native);
#endif
}

/* --- Logging ---------------------------------------------------------- */

static tod_log_level g_log_level = TOD_LOG_INFO;
static FILE *g_log_sink;
static uint64_t g_log_start_ns; /* 0 = first call not yet seen */

const char *tod_log_level_name(tod_log_level lvl)
{
  switch (lvl) {
  case TOD_LOG_DEBUG: return "DEBUG";
  case TOD_LOG_INFO:  return "INFO";
  case TOD_LOG_WARN:  return "WARN";
  default:            return "ERROR";
  }
}

void tod_log_set_level(tod_log_level lvl)
{
  g_log_level = lvl;
}

void tod_log_set_sink(FILE *sink)
{
  g_log_sink = sink;
}

void tod_log(tod_log_level lvl, const char *fmt, ...)
{
  FILE *f = g_log_sink ? g_log_sink : stderr;
  uint64_t rel;
  va_list ap;

  if ((int)lvl < (int)g_log_level)
    return;
  if (!g_log_start_ns)
    g_log_start_ns = tod_now_ns();
  rel = tod_now_ns() - g_log_start_ns;
  fprintf(f, "[%6llu.%03llu] %-5s ",
          (unsigned long long)(rel / 1000000000ULL),
          (unsigned long long)((rel / 1000000ULL) % 1000ULL),
          tod_log_level_name(lvl));
  va_start(ap, fmt);
  vfprintf(f, fmt, ap);
  va_end(ap);
  fputc('\n', f);
}

/* --- Monotonic clock / sleep ------------------------------------------ */

uint64_t tod_now_ns(void)
{
#ifdef _WIN32
  uint64_t count = SDL_GetPerformanceCounter();
  uint64_t freq = SDL_GetPerformanceFrequency();
  return (count / freq) * 1000000000ULL +
         (count % freq) * 1000000000ULL / freq;
#else
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return (uint64_t)ts.tv_sec * 1000000000ULL + (uint64_t)ts.tv_nsec;
#endif
}

void tod_sleep_ms(uint32_t ms)
{
#ifdef _WIN32
  SDL_Delay(ms);
#else
  struct timespec ts = {
    .tv_sec = ms / 1000u,
    .tv_nsec = (long)(ms % 1000u) * 1000000L,
  };
  while (nanosleep(&ts, &ts) != 0 && errno == EINTR)
    ;
#endif
}

/* --- Settings INI ------------------------------------------------------ */

void tod_settings_init(tod_settings *s)
{
  memset(s, 0, sizeof *s);
}

static char *trim(char *str)
{
  char *end;

  while (*str == ' ' || *str == '\t' || *str == '\r' || *str == '\n')
    str++;
  end = str + strlen(str);
  while (end > str && (end[-1] == ' ' || end[-1] == '\t' ||
                       end[-1] == '\r' || end[-1] == '\n'))
    *--end = '\0';
  return str;
}

static tod_setting *find_slot(tod_settings *s, const char *key)
{
  size_t i;

  for (i = 0; i < s->count; i++)
    if (strcmp(s->items[i].key, key) == 0)
      return &s->items[i]; /* duplicate key: last one wins */
  if (s->count >= TOD_SETTINGS_MAX)
    return NULL;
  return &s->items[s->count++];
}

static void store(tod_settings *s, const char *section, const char *key,
                  const char *value)
{
  char full[TOD_SETTINGS_KEY_MAX];
  tod_setting *slot;
  size_t n;

  if (section && *section)
    n = (size_t)snprintf(full, sizeof full, "%s.%s", section, key);
  else
    n = (size_t)snprintf(full, sizeof full, "%s", key);
  if (n == 0 || n >= sizeof full || strlen(value) >= TOD_SETTINGS_VALUE_MAX) {
    s->skipped++;
    tod_log(TOD_LOG_WARN, "settings: skipped malformed line (key or value too long)");
    return;
  }
  slot = find_slot(s, full);
  if (!slot) {
    s->skipped++;
    tod_log(TOD_LOG_WARN, "settings: store full (>%d entries), skipped %s",
            TOD_SETTINGS_MAX, full);
    return;
  }
  strcpy(slot->key, full);
  strcpy(slot->value, value);
}

int tod_settings_load(tod_settings *s, const char *path)
{
  FILE *f;
  char line[512];
  char section[TOD_SETTINGS_KEY_MAX] = "";

  tod_settings_init(s);
  f = fopen(path, "rb");
  if (!f)
    return -1;
  while (fgets(line, sizeof line, f)) {
    char *p, *eq;
    size_t len = strlen(line);

    if (len + 1 == sizeof line && line[len - 1] != '\n') {
      /* physical line longer than the buffer: swallow the rest and drop
       * the whole line — a continuation fragment must never parse as a
       * setting (e.g. the tail of an overlong comment) */
      int ch;
      while ((ch = fgetc(f)) != EOF && ch != '\n')
        ;
      s->skipped++;
      tod_log(TOD_LOG_WARN, "settings: skipped overlong line");
      continue;
    }
    p = trim(line);

    if (*p == '\0' || *p == ';' || *p == '#')
      continue; /* blank or full-line comment */
    if (*p == '[') {
      char *close = strchr(p, ']');
      if (!close || (size_t)(close - p - 1) >= sizeof section) {
        s->skipped++;
        tod_log(TOD_LOG_WARN, "settings: skipped malformed section header");
        continue;
      }
      *close = '\0';
      snprintf(section, sizeof section, "%s", trim(p + 1));
      continue;
    }
    eq = strchr(p, '=');
    if (!eq) {
      s->skipped++;
      tod_log(TOD_LOG_WARN, "settings: skipped line without '='");
      continue;
    }
    *eq = '\0';
    store(s, section, trim(p), trim(eq + 1));
  }
  fclose(f);
  return 0;
}

const char *tod_settings_get(const tod_settings *s, const char *key,
                             const char *def)
{
  size_t i;

  for (i = 0; i < s->count; i++)
    if (strcmp(s->items[i].key, key) == 0)
      return s->items[i].value;
  return def;
}

long tod_settings_get_long(const tod_settings *s, const char *key, long def)
{
  const char *v = tod_settings_get(s, key, NULL);
  char *end;
  long parsed;

  if (!v || *v == '\0')
    return def;
  parsed = strtol(v, &end, 10);
  if (end == v)
    return def; /* not a number */
  return parsed;
}

/* --- Neutral events ------------------------------------------------------ */

static const struct {
  tod_key key;
  const char *name;
  int sdl; /* SDL_Keycode (layout-dependent sym, not the scancode) */
} g_keys[TOD_KEY_COUNT] = {
  [TOD_KEY_UNKNOWN] = { TOD_KEY_UNKNOWN, "unknown", 0 },
  [TOD_KEY_UP] = { TOD_KEY_UP,      "up",      SDLK_UP },
  [TOD_KEY_DOWN] = { TOD_KEY_DOWN,    "down",    SDLK_DOWN },
  [TOD_KEY_LEFT] = { TOD_KEY_LEFT,    "left",    SDLK_LEFT },
  [TOD_KEY_RIGHT] = { TOD_KEY_RIGHT,   "right",   SDLK_RIGHT },
  [TOD_KEY_W] = { TOD_KEY_W,       "w",       SDLK_w },
  [TOD_KEY_A] = { TOD_KEY_A,       "a",       SDLK_a },
  [TOD_KEY_S] = { TOD_KEY_S,       "s",       SDLK_s },
  [TOD_KEY_D] = { TOD_KEY_D,       "d",       SDLK_d },
  [TOD_KEY_Q] = { TOD_KEY_Q,       "q",       SDLK_q },
  [TOD_KEY_E] = { TOD_KEY_E,       "e",       SDLK_e },
  [TOD_KEY_RETURN] = { TOD_KEY_RETURN,  "return",  SDLK_RETURN },
  [TOD_KEY_ESCAPE] = { TOD_KEY_ESCAPE,  "escape",  SDLK_ESCAPE },
  [TOD_KEY_SPACE] = { TOD_KEY_SPACE,   "space",   SDLK_SPACE },
  [TOD_KEY_TAB] = { TOD_KEY_TAB,     "tab",     SDLK_TAB },
  [TOD_KEY_LSHIFT] = { TOD_KEY_LSHIFT,  "lshift",  SDLK_LSHIFT },
  [TOD_KEY_1] = { TOD_KEY_1,       "1",       SDLK_1 },
  [TOD_KEY_2] = { TOD_KEY_2,       "2",       SDLK_2 },
  [TOD_KEY_3] = { TOD_KEY_3,       "3",       SDLK_3 },
  [TOD_KEY_4] = { TOD_KEY_4,       "4",       SDLK_4 },
  [TOD_KEY_G] = { TOD_KEY_G,       "g",       SDLK_g },
  [TOD_KEY_H] = { TOD_KEY_H,       "h",       SDLK_h },
  [TOD_KEY_I] = { TOD_KEY_I,       "i",       SDLK_i },
  [TOD_KEY_J] = { TOD_KEY_J,       "j",       SDLK_j },
  [TOD_KEY_K] = { TOD_KEY_K,       "k",       SDLK_k },
  [TOD_KEY_O] = { TOD_KEY_O,       "o",       SDLK_o },
  [TOD_KEY_P] = { TOD_KEY_P,       "p",       SDLK_p },
  [TOD_KEY_U] = { TOD_KEY_U,       "u",       SDLK_u },
  [TOD_KEY_F1] = { TOD_KEY_F1,      "f1",      SDLK_F1 },
  [TOD_KEY_F5] = { TOD_KEY_F5,      "f5",      SDLK_F5 },
  [TOD_KEY_F8] = { TOD_KEY_F8,      "f8",      SDLK_F8 },
  [TOD_KEY_F9] = { TOD_KEY_F9,      "f9",      SDLK_F9 },
  [TOD_KEY_F11] = { TOD_KEY_F11,     "f11",     SDLK_F11 },
  [TOD_KEY_F12] = { TOD_KEY_F12,     "f12",     SDLK_F12 },
  [TOD_KEY_RSHIFT] = { TOD_KEY_RSHIFT,  "rshift",  SDLK_RSHIFT },
  [TOD_KEY_LALT] = { TOD_KEY_LALT,    "lalt",    SDLK_LALT },
  [TOD_KEY_C] = { TOD_KEY_C,       "c",       SDLK_c },
  [TOD_KEY_L] = { TOD_KEY_L,       "l",       SDLK_l },
  [TOD_KEY_R] = { TOD_KEY_R,       "r",       SDLK_r },
  [TOD_KEY_V] = { TOD_KEY_V,       "v",       SDLK_v },
  [TOD_KEY_X] = { TOD_KEY_X,       "x",       SDLK_x },
  [TOD_KEY_M] = { TOD_KEY_M,       "m",       SDLK_m },
  [TOD_KEY_B] = { TOD_KEY_B,       "b",       SDLK_b },
  [TOD_KEY_F] = { TOD_KEY_F,       "f",       SDLK_f },
  [TOD_KEY_N] = { TOD_KEY_N,       "n",       SDLK_n },
  [TOD_KEY_T] = { TOD_KEY_T,       "t",       SDLK_t },
  [TOD_KEY_Y] = { TOD_KEY_Y,       "y",       SDLK_y },
  [TOD_KEY_5] = { TOD_KEY_5,       "5",       SDLK_5 },
  [TOD_KEY_6] = { TOD_KEY_6,       "6",       SDLK_6 },
  [TOD_KEY_7] = { TOD_KEY_7,       "7",       SDLK_7 },
  [TOD_KEY_RALT] = { TOD_KEY_RALT,    "ralt",    SDLK_RALT },
  [TOD_KEY_F2] = { TOD_KEY_F2,      "f2",      SDLK_F2 },
  [TOD_KEY_F3] = { TOD_KEY_F3,      "f3",      SDLK_F3 },
  [TOD_KEY_F4] = { TOD_KEY_F4,      "f4",      SDLK_F4 },
};

static const char *const g_pad_names[TOD_PAD_BUTTONS] = {
  "south", "east", "west", "north", "back", "guide", "start",
  "lstick", "rstick", "lshoulder", "rshoulder",
  "dpup", "dpdown", "dpleft", "dpright",
};

const char *tod_key_name(tod_key k)
{
  if ((int)k <= 0 || (int)k >= (int)TOD_KEY_COUNT)
    return NULL;
  return g_keys[k].name;
}

tod_key tod_key_from_name(const char *name)
{
  int i;

  for (i = 1; i < (int)TOD_KEY_COUNT; i++)
    if (strcmp(g_keys[i].name, name) == 0)
      return g_keys[i].key;
  return TOD_KEY_UNKNOWN;
}

const char *tod_pad_button_name(int b)
{
  if (b < 0 || b >= TOD_PAD_BUTTONS)
    return NULL;
  return g_pad_names[b];
}

int tod_pad_button_from_name(const char *name)
{
  int i;

  for (i = 0; i < TOD_PAD_BUTTONS; i++)
    if (strcmp(g_pad_names[i], name) == 0)
      return i;
  return -1;
}

static tod_key key_from_sdl(int sdl_sym)
{
  int i;

  for (i = 1; i < (int)TOD_KEY_COUNT; i++)
    if (g_keys[i].sdl == sdl_sym)
      return g_keys[i].key;
  return TOD_KEY_UNKNOWN;
}

/* Fixed translation ring — dropped on overflow, never grown (D-006). */
#define TOD_EV_RING 128
static tod_event g_ev_ring[TOD_EV_RING];
static size_t g_ev_head, g_ev_count;
static int g_ev_overflow; /* set on drop, read+cleared via tod_event_overflow */

static void ev_push(const tod_event *ev)
{
  size_t tail;

  if (g_ev_count == TOD_EV_RING) {
    /* overflow drops the OLDEST event: releases and controller removals
     * arrive last and must never be the lost side — a lost press resolves
     * to a guarded no-op release instead of a permanently stuck hold */
    tod_log(TOD_LOG_WARN, "events: ring full (%d), dropping oldest",
            TOD_EV_RING);
    g_ev_head = (g_ev_head + 1) % TOD_EV_RING;
    g_ev_overflow = 1;
  } else {
    g_ev_count++;
  }
  tail = (g_ev_head + g_ev_count - 1) % TOD_EV_RING;
  g_ev_ring[tail] = *ev;
}

int tod_event_poll(tod_event *ev)
{
  if (g_ev_count == 0)
    return 0;
  *ev = g_ev_ring[g_ev_head];
  g_ev_head = (g_ev_head + 1) % TOD_EV_RING;
  g_ev_count--;
  return 1;
}

int tod_event_overflow(void)
{
  int dropped = g_ev_overflow;

  g_ev_overflow = 0;
  return dropped;
}

/* Open controllers kept for translation; SDL_GameController is platform
 * property (ARCHITECTURE.md — SDL never leaves this module). */
#define TOD_CTL_OPEN 8
static struct {
  SDL_GameController *ctl;
  int id; /* SDL_JoystickID instance id */
} g_ctl[TOD_CTL_OPEN];

void tod_platform_rumble(uint32_t device_id, uint16_t low_freq, uint16_t high_freq, uint32_t duration_ms)
{
  for (int i = 0; i < TOD_CTL_OPEN; ++i)
    if (g_ctl[i].ctl && (!device_id || (uint32_t)g_ctl[i].id == device_id))
      (void)SDL_GameControllerRumble(g_ctl[i].ctl, low_freq, high_freq, duration_ms);
}

size_t tod_event_pads(uint32_t *ids, size_t max)
{
  size_t n = 0;
  int i;

  for (i = 0; i < TOD_CTL_OPEN && n < max; i++)
    if (g_ctl[i].ctl)
      ids[n++] = (uint32_t)g_ctl[i].id;
  return n;
}

const char *tod_event_pad_name(uint32_t id)
{
  int i;

  for (i = 0; i < TOD_CTL_OPEN; i++)
    if (g_ctl[i].ctl && (uint32_t)g_ctl[i].id == id)
      return SDL_GameControllerName(g_ctl[i].ctl);
  return NULL;
}

static void ctl_open(int device_index)
{
  SDL_GameController *ctl;
  SDL_Joystick *joy;
  tod_event ev;
  const char *name;
  int i, slot = -1;

  for (i = 0; i < TOD_CTL_OPEN; i++)
    if (!g_ctl[i].ctl)
      slot = i;
  if (slot < 0) {
    tod_log(TOD_LOG_WARN, "input: >%d controllers, ignoring one", TOD_CTL_OPEN);
    return;
  }
  ctl = SDL_GameControllerOpen(device_index);
  if (!ctl) {
    tod_log(TOD_LOG_WARN, "SDL_GameControllerOpen(%d): %s", device_index,
            SDL_GetError());
    return;
  }
  joy = SDL_GameControllerGetJoystick(ctl);
  g_ctl[slot].ctl = ctl;
  g_ctl[slot].id = SDL_JoystickInstanceID(joy);

  memset(&ev, 0, sizeof ev);
  ev.type = TOD_EV_PAD_ADDED;
  ev.device = (uint32_t)g_ctl[slot].id;
  name = SDL_GameControllerName(ctl);
  snprintf(ev.name, sizeof ev.name, "%s", name ? name : "controller");
  ev_push(&ev);
  tod_log(TOD_LOG_INFO, "input: controller added \"%s\" (id %d)",
          ev.name, g_ctl[slot].id);
}

static void ctl_close(int instance_id)
{
  int i;

  for (i = 0; i < TOD_CTL_OPEN; i++) {
    if (g_ctl[i].ctl && g_ctl[i].id == instance_id) {
      tod_event ev;

      memset(&ev, 0, sizeof ev);
      ev.type = TOD_EV_PAD_REMOVED;
      ev.device = (uint32_t)instance_id;
      ev_push(&ev);
      SDL_GameControllerClose(g_ctl[i].ctl);
      g_ctl[i].ctl = NULL;
      g_ctl[i].id = 0;
      tod_log(TOD_LOG_INFO, "input: controller removed (id %d)", instance_id);
      return;
    }
  }
}

/* --- SDL2 window -------------------------------------------------------- */

static int g_sdl_ready; /* SDL_Init(VIDEO|GAMECONTROLLER) owned by this unit */

int tod_window_init(tod_window *w, int width, int height, int fullscreen)
{
  SDL_Window *win;
  int inited_here = 0;

  memset(w, 0, sizeof *w);
  if (!g_sdl_ready) {
#ifdef SDL_MAIN_HANDLED
    SDL_SetMainReady();
#endif
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMECONTROLLER) != 0) {
      tod_log(TOD_LOG_ERROR, "SDL_Init(video+gamecontroller): %s",
              SDL_GetError());
      return -1;
    }
    g_sdl_ready = 1;
    inited_here = 1;
  }
  win = SDL_CreateWindow("Throne of Darkness (todport)",
                         SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
                         width, height,
                         fullscreen ? SDL_WINDOW_FULLSCREEN_DESKTOP
                                    : SDL_WINDOW_RESIZABLE);
  if (!win) {
    tod_log(TOD_LOG_ERROR, "SDL_CreateWindow(%dx%d): %s", width, height,
            SDL_GetError());
    if (inited_here) { /* release what this call acquired, leave no
                        * initialized-but-windowless SDL behind */
      g_sdl_ready = 0;
      SDL_Quit();
    }
    return -1;
  }
  w->window = win;
  w->width = width;
  w->height = height;
  tod_log(TOD_LOG_INFO, "window %dx%d %s (driver %s)", width, height,
          fullscreen ? "fullscreen" : "windowed", SDL_GetCurrentVideoDriver());
  return 0;
}

void tod_window_set_fullscreen(tod_window *w, bool on)
{
  if (!w || !w->window)
    return;
  (void)SDL_SetWindowFullscreen((SDL_Window *)w->window,
      on ? (w->fullscreen_exclusive ? SDL_WINDOW_FULLSCREEN : SDL_WINDOW_FULLSCREEN_DESKTOP) : 0);
}

void tod_window_set_fullscreen_mode(tod_window *w, bool exclusive)
{
  if (w) w->fullscreen_exclusive = exclusive;
}

bool tod_window_is_fullscreen(const tod_window *w)
{
  if (!w || !w->window)
    return false;
  return (SDL_GetWindowFlags((SDL_Window *)w->window) &
          (SDL_WINDOW_FULLSCREEN | SDL_WINDOW_FULLSCREEN_DESKTOP)) != 0;
}

static void translate(SDL_Event *e)
{
  tod_event ev;

  memset(&ev, 0, sizeof ev);
  switch (e->type) {
  case SDL_KEYDOWN:
  case SDL_KEYUP:
    ev.type = TOD_EV_KEY;
    ev.down = e->type == SDL_KEYDOWN;
    ev.code = (int16_t)(e->key.keysym.scancode == SDL_SCANCODE_F8 ?
                        TOD_KEY_F8 :
                        e->key.keysym.scancode == SDL_SCANCODE_RALT ? TOD_KEY_RALT :
                        e->key.keysym.scancode == SDL_SCANCODE_F2 ? TOD_KEY_F2 :
                        e->key.keysym.scancode == SDL_SCANCODE_F3 ? TOD_KEY_F3 :
                        e->key.keysym.scancode == SDL_SCANCODE_F4 ? TOD_KEY_F4 :
                        key_from_sdl((int)e->key.keysym.sym));
    if (e->key.repeat)
      return; /* edges only — held state lives in the input layer */
    ev_push(&ev);
    break;
  case SDL_MOUSEBUTTONDOWN:
  case SDL_MOUSEBUTTONUP:
    if (e->button.which == SDL_TOUCH_MOUSEID)
      return; /* synthetic mouse from touch: filtered here, touch arrives
               * as TOD_EV_TOUCH (D-003a menu-only boundary, B-010) */
    ev.type = TOD_EV_MOUSE_BUTTON;
    ev.down = e->type == SDL_MOUSEBUTTONDOWN;
    ev.device = e->button.which;
    ev.code = (int16_t)e->button.button; /* 1 left / 2 middle / 3 right */
    ev.x = e->button.x;
    ev.y = e->button.y;
    ev_push(&ev);
    break;
  case SDL_MOUSEMOTION:
    if (e->motion.which == SDL_TOUCH_MOUSEID)
      return;
    ev.type = TOD_EV_MOUSE_MOTION;
    ev.device = e->motion.which;
    ev.x = e->motion.x;
    ev.y = e->motion.y;
    ev_push(&ev);
    break;
  case SDL_MOUSEWHEEL:
    if (e->wheel.which == SDL_TOUCH_MOUSEID)
      return;
    ev.type = TOD_EV_MOUSE_WHEEL;
    ev.device = e->wheel.which;
    ev.value = e->wheel.y;
    ev_push(&ev);
    break;
  case SDL_CONTROLLERDEVICEADDED:
    ctl_open(e->cdevice.which); /* device index here, not instance id */
    break;
  case SDL_CONTROLLERDEVICEREMOVED:
    ctl_close((int)e->cdevice.which);
    break;
  case SDL_CONTROLLERBUTTONDOWN:
  case SDL_CONTROLLERBUTTONUP:
    ev.type = TOD_EV_PAD_BUTTON;
    ev.down = e->type == SDL_CONTROLLERBUTTONDOWN;
    ev.device = (uint32_t)e->cbutton.which;
    ev.code = (int16_t)e->cbutton.button;
    ev_push(&ev);
    break;
  case SDL_CONTROLLERAXISMOTION:
    ev.type = TOD_EV_PAD_AXIS;
    ev.device = (uint32_t)e->caxis.which;
    ev.code = (int16_t)e->caxis.axis;
    ev.value = e->caxis.value;
    ev_push(&ev);
    break;
  case SDL_FINGERDOWN:
  case SDL_FINGERMOTION:
  case SDL_FINGERUP:
    ev.type = TOD_EV_TOUCH;
    ev.down = e->type == SDL_FINGERDOWN;
    if (e->type == SDL_FINGERMOTION) {
      ev.down = 1; /* touch stays "pressed" while moving */
      ev.motion = 1; /* but it is not a new contact starting a gesture */
    }
    /* full-width ids: truncating touchId/fingerId could alias distinct
     * fingers onto the tracked gesture */
    ev.touch_device_id = (int64_t)e->tfinger.touchId;
    ev.touch_finger_id = (int64_t)e->tfinger.fingerId;
    ev.fx = e->tfinger.x;
    ev.fy = e->tfinger.y;
    ev_push(&ev);
    break;
  case SDL_WINDOWEVENT:
    /* focus loss means releases happened outside the window: report it so
     * the input layer can drop everything it believes held */
    if (e->window.event == SDL_WINDOWEVENT_FOCUS_GAINED ||
        e->window.event == SDL_WINDOWEVENT_FOCUS_LOST) {
      ev.type = TOD_EV_FOCUS;
      ev.down = e->window.event == SDL_WINDOWEVENT_FOCUS_GAINED;
      ev_push(&ev);
    }
    break;
  default:
    break;
  }
}

void tod_window_shutdown(tod_window *w)
{
  int i;

  for (i = 0; i < TOD_CTL_OPEN; i++) {
    if (g_ctl[i].ctl) {
      SDL_GameControllerClose(g_ctl[i].ctl);
      g_ctl[i].ctl = NULL;
      g_ctl[i].id = 0;
    }
  }
  g_ev_head = g_ev_count = 0;
  g_ev_overflow = 0;
  if (w->window)
    SDL_DestroyWindow((SDL_Window *)w->window);
  memset(w, 0, sizeof *w);
  if (g_sdl_ready) {
    g_sdl_ready = 0;
    SDL_Quit();
  }
}

int tod_window_pump_events(void)
{
  SDL_Event ev;
  int quit = 0;

  while (SDL_PollEvent(&ev)) {
    if (ev.type == SDL_QUIT)
      quit = 1;
    else if (ev.type == SDL_WINDOWEVENT &&
             ev.window.event == SDL_WINDOWEVENT_CLOSE)
      quit = 1;
    else
      translate(&ev);
  }
  return quit;
}

void tod_window_set_cursor_visible(bool visible)
{
  if (g_sdl_ready)
    SDL_ShowCursor(visible ? SDL_ENABLE : SDL_DISABLE);
}
