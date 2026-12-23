/* SPDX-License-Identifier: GPL-3.0-or-later */
/* platform (L0-2): logging, monotonic clock/sleep adapters, settings INI
 * reader and the SDL2 window. Audio devices and XDG path helpers arrive
 * with their slices (L4 / storage plan). */
#ifdef __linux__
#define _GNU_SOURCE
#elif !defined(__APPLE__) && !defined(__FreeBSD__) && \
      !defined(__OpenBSD__) && !defined(__NetBSD__)
#define _POSIX_C_SOURCE 200809L
#endif

#include "platform/platform.h"

#include "core/sha256.h"

#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/file.h>
#include <linux/magic.h>
#include <sys/vfs.h>
#include <time.h>
#include <unistd.h>

#if defined(TOD_HAVE_GETRANDOM)
#include <sys/random.h>
#endif

#if defined(TOD_HAVE_C11_THREADS)
#include <threads.h>
#elif defined(TOD_HAVE_PTHREAD)
#include <pthread.h>
#else
#error "Configure requires C11 <threads.h> or POSIX pthreads"
#endif

#include <SDL.h>

const char *tod_platform_component(void)
{
  return "platform";
}

struct tod_mutex {
#if defined(TOD_HAVE_C11_THREADS)
  mtx_t native;
#else
  pthread_mutex_t native;
#endif
};

tod_mutex *tod_mutex_create(void)
{
  tod_mutex *m = malloc(sizeof(*m));
  if (!m)
    return NULL;
#if defined(TOD_HAVE_C11_THREADS)
  bool initialized = mtx_init(&m->native, mtx_plain) == thrd_success;
#else
  bool initialized = pthread_mutex_init(&m->native, NULL) == 0;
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
#else
  pthread_mutex_destroy(&m->native);
#endif
  free(m);
}

bool tod_mutex_lock(tod_mutex *m)
{
#if defined(TOD_HAVE_C11_THREADS)
  return mtx_lock(&m->native) == thrd_success;
#else
  return pthread_mutex_lock(&m->native) == 0;
#endif
}

void tod_mutex_unlock(tod_mutex *m)
{
#if defined(TOD_HAVE_C11_THREADS)
  mtx_unlock(&m->native);
#else
  pthread_mutex_unlock(&m->native);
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
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return (uint64_t)ts.tv_sec * 1000000000ULL + (uint64_t)ts.tv_nsec;
}

void tod_sleep_ms(uint32_t ms)
{
  struct timespec ts = {
    .tv_sec = ms / 1000u,
    .tv_nsec = (long)(ms % 1000u) * 1000000L,
  };
  while (nanosleep(&ts, &ts) != 0 && errno == EINTR)
    ;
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
  { TOD_KEY_UNKNOWN, "unknown", 0 },
  { TOD_KEY_UP,      "up",      SDLK_UP },
  { TOD_KEY_DOWN,    "down",    SDLK_DOWN },
  { TOD_KEY_LEFT,    "left",    SDLK_LEFT },
  { TOD_KEY_RIGHT,   "right",   SDLK_RIGHT },
  { TOD_KEY_W,       "w",       SDLK_w },
  { TOD_KEY_A,       "a",       SDLK_a },
  { TOD_KEY_S,       "s",       SDLK_s },
  { TOD_KEY_D,       "d",       SDLK_d },
  { TOD_KEY_Q,       "q",       SDLK_q },
  { TOD_KEY_E,       "e",       SDLK_e },
  { TOD_KEY_RETURN,  "return",  SDLK_RETURN },
  { TOD_KEY_ESCAPE,  "escape",  SDLK_ESCAPE },
  { TOD_KEY_SPACE,   "space",   SDLK_SPACE },
  { TOD_KEY_TAB,     "tab",     SDLK_TAB },
  { TOD_KEY_LSHIFT,  "lshift",  SDLK_LSHIFT },
  { TOD_KEY_1,       "1",       SDLK_1 },
  { TOD_KEY_2,       "2",       SDLK_2 },
  { TOD_KEY_3,       "3",       SDLK_3 },
  { TOD_KEY_4,       "4",       SDLK_4 },
  { TOD_KEY_G,       "g",       SDLK_g },
  { TOD_KEY_H,       "h",       SDLK_h },
  { TOD_KEY_I,       "i",       SDLK_i },
  { TOD_KEY_K,       "k",       SDLK_k },
  { TOD_KEY_P,       "p",       SDLK_p },
  { TOD_KEY_U,       "u",       SDLK_u },
  { TOD_KEY_F1,      "f1",      SDLK_F1 },
  { TOD_KEY_F5,      "f5",      SDLK_F5 },
  { TOD_KEY_F9,      "f9",      SDLK_F9 },
  { TOD_KEY_F11,     "f11",     SDLK_F11 },
  { TOD_KEY_F12,     "f12",     SDLK_F12 },
  { TOD_KEY_RSHIFT,  "rshift",  SDLK_RSHIFT },
  { TOD_KEY_LALT,    "lalt",    SDLK_LALT },
  { TOD_KEY_C,       "c",       SDLK_c },
  { TOD_KEY_L,       "l",       SDLK_l },
  { TOD_KEY_R,       "r",       SDLK_r },
  { TOD_KEY_V,       "v",       SDLK_v },
  { TOD_KEY_X,       "x",       SDLK_x },
  { TOD_KEY_M,       "m",       SDLK_m },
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
  (void)SDL_SetWindowFullscreen((SDL_Window *)w->window, on ? SDL_WINDOW_FULLSCREEN_DESKTOP : 0);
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
    ev.code = (int16_t)key_from_sdl((int)e->key.keysym.sym);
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

#ifndef O_PATH
#error "Configure requires Linux O_PATH"
#endif

static bool is_virtual_pseudo_fs(unsigned long ftype)
{
  switch (ftype) {
  case PROC_SUPER_MAGIC:
  case SYSFS_MAGIC:
  case DEBUGFS_MAGIC:
  case TRACEFS_MAGIC:
  case SECURITYFS_MAGIC:
  case SELINUX_MAGIC:
  case SMACK_MAGIC:
  case CGROUP_SUPER_MAGIC:
  case CGROUP2_SUPER_MAGIC:
  case PSTOREFS_MAGIC:
  case EFIVARFS_MAGIC:
  case XENFS_SUPER_MAGIC:
  case OPENPROM_SUPER_MAGIC:
  case BINFMTFS_MAGIC:
  case DEVPTS_SUPER_MAGIC:
  case FUTEXFS_SUPER_MAGIC:
  case PIPEFS_MAGIC:
  case SOCKFS_MAGIC:
  case USBDEVICE_SUPER_MAGIC:
  case ANON_INODE_FS_MAGIC:
  case BDEVFS_MAGIC:
  case MTD_INODE_FS_MAGIC:
  case 0x62656570UL: /* configfs */
  case 0x65735543UL: /* fusectl */
#ifdef RDTGROUP_SUPER_MAGIC
  case RDTGROUP_SUPER_MAGIC:
#endif
#ifdef BINDERFS_SUPER_MAGIC
  case BINDERFS_SUPER_MAGIC:
#endif
#ifdef NSFS_MAGIC
  case NSFS_MAGIC:
#endif
#ifdef BPF_FS_MAGIC
  case BPF_FS_MAGIC:
#endif
#ifdef DMA_BUF_MAGIC
  case DMA_BUF_MAGIC:
#endif
#ifdef DEVMEM_MAGIC
  case DEVMEM_MAGIC:
#endif
#ifdef SECRETMEM_MAGIC
  case SECRETMEM_MAGIC:
#endif
#ifdef PID_FS_MAGIC
  case PID_FS_MAGIC:
#endif
    return true;
  default:
    return false;
  }
}

tod_platform_open_status tod_platform_open_regular_ro(const char *path,
                                                     FILE **out_fp,
                                                     uint64_t *out_size)
{
  if (out_fp)
    *out_fp = NULL;
  if (out_size)
    *out_size = 0;
  if (!out_fp || !path || !*path)
    return TOD_PLATFORM_OPEN_IO;

  struct stat pre, st;
  int pfd, fd = -1;
  FILE *fp;

  do {
    pfd = open(path, O_PATH | O_CLOEXEC);
  } while (pfd < 0 && errno == EINTR);
  if (pfd < 0)
    return TOD_PLATFORM_OPEN_IO;
  if (fstat(pfd, &pre) < 0) {
    int err = errno;
    close(pfd);
    errno = err;
    return TOD_PLATFORM_OPEN_IO;
  }
  if (!S_ISREG(pre.st_mode)) {
    close(pfd);
    return TOD_PLATFORM_OPEN_NOT_REGULAR;
  }
  struct statfs fs;
  if (fstatfs(pfd, &fs) < 0) {
    int err = errno;
    close(pfd);
    errno = err;
    return TOD_PLATFORM_OPEN_IO;
  }
  if (is_virtual_pseudo_fs((unsigned long)fs.f_type)) {
    close(pfd);
    return TOD_PLATFORM_OPEN_NOT_REGULAR;
  }

  char proc_path[64];
  snprintf(proc_path, sizeof(proc_path), "/proc/self/fd/%d", pfd);
  do {
    fd = open(proc_path, O_RDONLY | O_NONBLOCK | O_NOCTTY | O_CLOEXEC);
  } while (fd < 0 && errno == EINTR);
  if (fd < 0) {
    int open_err = errno;
    close(pfd);
    errno = open_err;
    return TOD_PLATFORM_OPEN_IO;
  }

  if (fstat(fd, &st) < 0)
    goto io_error;
  if (!S_ISREG(st.st_mode)) {
    close(fd);
    close(pfd);
    return TOD_PLATFORM_OPEN_NOT_REGULAR;
  }
  if (st.st_size < 0 || st.st_dev != pre.st_dev || st.st_ino != pre.st_ino)
    goto io_error;
  close(pfd);
  pfd = -1;

  fp = fdopen(fd, "rb");
  if (!fp)
    goto io_error;
  *out_fp = fp;
  if (out_size)
    *out_size = (uint64_t)st.st_size;
  return TOD_PLATFORM_OPEN_OK;

io_error:
  {
    int saved_err = errno;
    close(fd);
    if (pfd >= 0)
      close(pfd);
    errno = saved_err;
  }
  return TOD_PLATFORM_OPEN_IO;
}

bool tod_platform_sha256_file(const char *path, uint8_t out[32])
{
  if (!path || !out)
    return false;
  FILE *fp = NULL;
  if (tod_platform_open_regular_ro(path, &fp, NULL) != TOD_PLATFORM_OPEN_OK)
    return false;
  bool ok = tod_sha256_stream(fp, out);
  return fclose(fp) == 0 && ok;
}

bool tod_platform_random_bytes(void *out, size_t len)
{
  if (len == 0)
    return true;
  if (!out)
    return false;

#if defined(TOD_HAVE_GETRANDOM)
  unsigned char *dst = out;
  size_t done = 0;
  while (done < len) {
    ssize_t n = getrandom(dst + done, len - done, 0);
    if (n < 0 && errno == EINTR)
      continue;
    if (n <= 0) {
      memset(out, 0, len);
      return false;
    }
    done += (size_t)n;
  }
  return true;
#elif defined(TOD_HAVE_ARC4RANDOM_BUF)
  arc4random_buf(out, len);
  return true;
#else
#error "Configure requires getrandom or arc4random_buf"
#endif
}

static bool dirfd_in_tmp(int dirfd)
{
  struct stat st, tmp_st;
  if (fstat(dirfd, &st) != 0 || stat("/tmp", &tmp_st) != 0)
    return true;
  if (st.st_dev == tmp_st.st_dev && st.st_ino == tmp_st.st_ino)
    return true;

  char proc_fd[64];
  int len = snprintf(proc_fd, sizeof proc_fd, "/proc/self/fd/%d", dirfd);
  if (len < 0 || (size_t)len >= sizeof proc_fd)
    return true;

  char resolved[4096];
  ssize_t n = readlink(proc_fd, resolved, sizeof resolved);
  if (n > 0 && (size_t)n < sizeof resolved) {
    resolved[n] = '\0';
    return strcmp(resolved, "/tmp") == 0 || strncmp(resolved, "/tmp/", 5) == 0;
  }

  int cur = dirfd;
  struct stat cur_st = st;
  for (int depth = 0; depth < 256; ++depth) {
    int parent = openat(cur, "..", O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (cur != dirfd)
      close(cur);
    if (parent < 0)
      return true;

    struct stat parent_st;
    if (fstat(parent, &parent_st) != 0 ||
        (parent_st.st_dev == tmp_st.st_dev && parent_st.st_ino == tmp_st.st_ino)) {
      close(parent);
      return true;
    }
    if (parent_st.st_dev == cur_st.st_dev && parent_st.st_ino == cur_st.st_ino) {
      close(parent);
      return false;
    }
    cur = parent;
    cur_st = parent_st;
  }
  close(cur);
  return true;
}

bool tod_platform_dir_in_tmp(const char *dir_path)
{
  if (!dir_path || !*dir_path)
    return true;
  int fd = open(dir_path, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
  if (fd < 0)
    return true;
  bool in_tmp = dirfd_in_tmp(fd);
  close(fd);
  return in_tmp;
}

bool tod_platform_path_in_tmp(const char *file_path)
{
  if (!file_path || !*file_path)
    return true;
  const char *slash = strrchr(file_path, '/');
  char *dir = slash ? strndup(file_path, (size_t)(slash - file_path) + 1) : NULL;
  if (slash && !dir)
    return true;
  bool in_tmp = tod_platform_dir_in_tmp(dir ? dir : ".");
  free(dir);

  if (!in_tmp) {
    char *resolved = realpath(file_path, NULL);
    if (resolved) {
      in_tmp = strcmp(resolved, "/tmp") == 0 || strncmp(resolved, "/tmp/", 5) == 0;
      free(resolved);
    }
  }
  return in_tmp;
}

static int write_all_fd(int fd, const void *data, size_t len)
{
  const uint8_t *bytes = data;
  size_t written = 0;
  while (written < len) {
    size_t chunk = len - written;
    if (chunk > (size_t)SSIZE_MAX)
      chunk = (size_t)SSIZE_MAX;
    ssize_t n = write(fd, bytes + written, chunk);
    if (n < 0 && errno == EINTR)
      continue;
    if (n <= 0)
      return -1;
    written += (size_t)n;
  }
  return 0;
}

static int open_validated_parent_dir(const char *path, int *out_dirfd, char base_out[200])
{
  if (!path || !*path || strcmp(path, "/tmp") == 0)
    return -1;

  for (const char *segment = path; *segment;) {
    size_t segment_len = strcspn(segment, "/");
    if (segment_len == 2 && memcmp(segment, "..", 2) == 0)
      return -1;
    segment += segment_len;
    if (*segment == '/')
      ++segment;
  }

  const char *slash = strrchr(path, '/');
  const char *base = slash ? slash + 1 : path;
  size_t base_len = strlen(base);
  if (base_len == 0 || base_len >= 200 || strcmp(base, ".") == 0 || strcmp(base, "..") == 0)
    return -1;

  char *dir = slash ? strndup(path, (size_t)(slash - path) + 1) : NULL;
  if (slash && !dir)
    return -1;
  int dirfd = open(dir ? dir : ".", O_RDONLY | O_DIRECTORY | O_CLOEXEC);
  free(dir);
  if (dirfd < 0)
    return -1;
  if (dirfd_in_tmp(dirfd)) {
    close(dirfd);
    return -1;
  }

  memcpy(base_out, base, base_len + 1);
  *out_dirfd = dirfd;
  return 0;
}

int tod_platform_ensure_dir(const char *dir_path)
{
  if (!dir_path || !*dir_path)
    return -1;

  char path[512];
  size_t len = strnlen(dir_path, sizeof path);
  if (len == sizeof path)
    return -1;
  while (len > 1 && dir_path[len - 1] == '/')
    --len;
  memcpy(path, dir_path, len);
  path[len] = '\0';

  if (strcmp(path, ".") == 0)
    return tod_platform_dir_in_tmp(".") ? -1 : 0;

  int parent_fd;
  char base[200];
  if (open_validated_parent_dir(path, &parent_fd, base) != 0)
    return -1;
  if (mkdirat(parent_fd, base, 0700) != 0 && errno != EEXIST) {
    close(parent_fd);
    return -1;
  }

  int dfd = openat(parent_fd, base, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
  close(parent_fd);
  if (dfd < 0)
    return -1;

  struct stat st;
  bool valid = fstat(dfd, &st) == 0 && S_ISDIR(st.st_mode) &&
               st.st_uid == geteuid() && !dirfd_in_tmp(dfd);
  close(dfd);
  return valid ? 0 : -1;
}

static bool random_hex(char out[17])
{
  static const char hex[] = "0123456789abcdef";
  uint8_t random[8];
  if (!tod_platform_random_bytes(random, sizeof random))
    return false;
  for (size_t i = 0; i < sizeof random; ++i) {
    out[2 * i] = hex[random[i] >> 4];
    out[2 * i + 1] = hex[random[i] & 15];
  }
  out[16] = '\0';
  return true;
}

int tod_platform_write_atomic(const char *path, const void *data, size_t len)
{
  int dirfd;
  char base[200];
  if ((!data && len > 0) || open_validated_parent_dir(path, &dirfd, base) != 0)
    return -1;

  int result = -1;
  char tmp[] = ".todtmp.0000000000000000";
  if (!random_hex(tmp + 8) || strcmp(tmp, base) == 0)
    goto close_dir;

  int fd = openat(dirfd, tmp,
                  O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0600);
  if (fd < 0)
    goto close_dir;

  bool synced = write_all_fd(fd, data, len) == 0 && fsync(fd) == 0;
  int closed = close(fd);
  if (!synced || closed != 0 || renameat(dirfd, tmp, dirfd, base) != 0) {
    unlinkat(dirfd, tmp, 0);
    goto close_dir;
  }
  if (fsync(dirfd) == 0)
    result = 0;

close_dir:
  if (close(dirfd) != 0)
    return -1;
  return result;
}

static uint8_t *read_buffer_fd(int fd, size_t len, bool require_eof)
{
  uint8_t *data = malloc(len ? len : 1);
  if (!data)
    return NULL;

  size_t used = 0;
  while (used < len) {
    size_t chunk = len - used;
    if (chunk > (size_t)SSIZE_MAX)
      chunk = (size_t)SSIZE_MAX;
    ssize_t n = read(fd, data + used, chunk);
    if (n < 0 && errno == EINTR)
      continue;
    if (n <= 0)
      goto fail;
    used += (size_t)n;
  }
  if (require_eof) {
    uint8_t extra;
    ssize_t n;
    do {
      n = read(fd, &extra, 1);
    } while (n < 0 && errno == EINTR);
    if (n != 0)
      goto fail;
  }
  return data;

fail:
  free(data);
  return NULL;
}

int tod_platform_read_file(const char *path, size_t max_bytes,
                           uint8_t **out_data, size_t *out_len)
{
  if (!path || !out_data || !out_len || max_bytes == 0)
    return -1;

  FILE *fp;
  uint64_t sz;
  if (tod_platform_open_regular_ro(path, &fp, &sz) != TOD_PLATFORM_OPEN_OK)
    return -1;
  if (sz > max_bytes) {
    fclose(fp);
    return -1;
  }

  size_t len = (size_t)sz;
  uint8_t *data = read_buffer_fd(fileno(fp), len, false);
  if (fclose(fp) != 0 || !data) {
    free(data);
    return -1;
  }
  *out_data = data;
  *out_len = len;
  return 0;
}

struct tod_platform_reserved_file {
  int parent_fd;
  int dirfd;
  int fd;
  dev_t subdir_dev;
  ino_t subdir_ino;
  dev_t dev;
  ino_t ino;
  char subdir[64];
  char base[200];
  char display_path[512];
};

static bool regular_inode(const struct stat *st, dev_t dev, ino_t ino)
{
  return S_ISREG(st->st_mode) && st->st_dev == dev && st->st_ino == ino;
}

static bool regular_inode_at(int dirfd, const char *base, dev_t dev, ino_t ino)
{
  struct stat st;
  return fstatat(dirfd, base, &st, AT_SYMLINK_NOFOLLOW) == 0 &&
         regular_inode(&st, dev, ino);
}

static bool reserved_subdir_matches(const tod_platform_reserved_file *rf)
{
  struct stat st;
  return fstatat(rf->parent_fd, rf->subdir, &st, AT_SYMLINK_NOFOLLOW) == 0 &&
         S_ISDIR(st.st_mode) && st.st_uid == geteuid() && (st.st_mode & 0077) == 0 &&
         st.st_dev == rf->subdir_dev && st.st_ino == rf->subdir_ino;
}

static bool storage_fd(int fd)
{
  struct statfs fs;
  return fstatfs(fd, &fs) == 0 && !is_virtual_pseudo_fs((unsigned long)fs.f_type);
}

struct tod_platform_lock {
  int fd;
};

tod_platform_lock *tod_platform_lock_acquire(const char *lock_path)
{
  int dirfd;
  char base[200];
  if (open_validated_parent_dir(lock_path, &dirfd, base) != 0)
    return NULL;

  int fd = openat(dirfd, base, O_RDWR | O_CREAT | O_NOFOLLOW | O_CLOEXEC, 0600);
  close(dirfd);
  if (fd < 0)
    return NULL;

  struct stat st;
  if (fstat(fd, &st) != 0 || !S_ISREG(st.st_mode) ||
      st.st_uid != geteuid() || !storage_fd(fd)) {
    close(fd);
    return NULL;
  }

  int result;
  do {
    result = flock(fd, LOCK_EX | LOCK_NB);
  } while (result != 0 && errno == EINTR);
  if (result != 0) {
    close(fd);
    return NULL;
  }

  tod_platform_lock *lk = malloc(sizeof *lk);
  if (!lk) {
    close(fd);
    return NULL;
  }
  lk->fd = fd;
  return lk;
}

void tod_platform_lock_release(tod_platform_lock *lk)
{
  if (!lk)
    return;
  (void)flock(lk->fd, LOCK_UN);
  close(lk->fd);
  free(lk);
}

static int create_reserved_file(tod_platform_reserved_file *rf)
{
  int fd = openat(rf->dirfd, rf->base,
                  O_RDWR | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0600);
  if (fd < 0)
    return -1;

  struct stat st;
  if (fstat(fd, &st) == 0) {
    if (S_ISREG(st.st_mode) && st.st_uid == geteuid() && storage_fd(fd)) {
      rf->fd = fd;
      rf->dev = st.st_dev;
      rf->ino = st.st_ino;
      return 0;
    }
    if (regular_inode_at(rf->dirfd, rf->base, st.st_dev, st.st_ino))
      unlinkat(rf->dirfd, rf->base, 0);
  }
  close(fd);
  return -1;
}

tod_platform_reserved_file *tod_platform_reserve_temp(const char *const *dirs,
                                                      size_t dir_count,
                                                      const char *prefix)
{
  if (!dirs || dir_count == 0 || !prefix)
    return NULL;
  size_t prefix_len = strlen(prefix);
  if (prefix_len == 0 || prefix_len > 32 || strcmp(prefix, ".") == 0 ||
      strcmp(prefix, "..") == 0 ||
      strspn(prefix, "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789._-") != prefix_len)
    return NULL;

  tod_platform_reserved_file *rf = calloc(1, sizeof *rf);
  if (!rf)
    return NULL;
  memcpy(rf->base, "smoke.todsav", sizeof "smoke.todsav");
  for (size_t i = 0; i < dir_count; ++i) {
    const char *dir = dirs[i];
    if (!dir || !*dir)
      continue;
    rf->parent_fd = open(dir, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (rf->parent_fd < 0)
      continue;
    if (dirfd_in_tmp(rf->parent_fd)) {
      close(rf->parent_fd);
      continue;
    }

    for (int attempt = 0; attempt < 4; ++attempt) {
      char suffix[17];
      if (!random_hex(suffix))
        break;
      snprintf(rf->subdir, sizeof rf->subdir, "%.32s_%s", prefix, suffix);
      if (mkdirat(rf->parent_fd, rf->subdir, 0700) != 0) {
        if (errno == EEXIST)
          continue;
        break;
      }

      rf->dirfd = openat(rf->parent_fd, rf->subdir,
                         O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
      if (rf->dirfd < 0)
        break;
      struct stat dst;
      if (fstat(rf->dirfd, &dst) == 0) {
        rf->subdir_dev = dst.st_dev;
        rf->subdir_ino = dst.st_ino;
        if (S_ISDIR(dst.st_mode) && dst.st_uid == geteuid() &&
            (dst.st_mode & 0077) == 0 && !dirfd_in_tmp(rf->dirfd) &&
            create_reserved_file(rf) == 0) {
          snprintf(rf->display_path, sizeof rf->display_path, "%s%s%s/%s",
                   dir, dir[strlen(dir) - 1] == '/' ? "" : "/", rf->subdir, rf->base);
          return rf;
        }
        if (dst.st_uid == geteuid() && (dst.st_mode & 0077) == 0 &&
            reserved_subdir_matches(rf))
          unlinkat(rf->parent_fd, rf->subdir, AT_REMOVEDIR);
      }
      close(rf->dirfd);
      break;
    }
    close(rf->parent_fd);
  }
  free(rf);
  return NULL;
}

const char *tod_platform_reserved_path(const tod_platform_reserved_file *rf)
{
  return rf ? rf->display_path : NULL;
}

int tod_platform_reserved_write(tod_platform_reserved_file *rf, const void *data, size_t len)
{
  if (!rf || rf->dirfd < 0 || rf->fd < 0 || (!data && len > 0) ||
      rf->parent_fd < 0 || !reserved_subdir_matches(rf))
    return -1;
  struct stat fst;
  if (fstat(rf->fd, &fst) != 0 || !regular_inode(&fst, rf->dev, rf->ino) ||
      fst.st_nlink < 1 || !regular_inode_at(rf->dirfd, rf->base, rf->dev, rf->ino))
    return -1;

  char tmp[] = ".todtmp.0000000000000000";
  if (!random_hex(tmp + 8))
    return -1;
  int tmp_fd = openat(rf->dirfd, tmp,
                      O_RDWR | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0600);
  if (tmp_fd < 0)
    return -1;

  struct stat new_st;
  if (write_all_fd(tmp_fd, data, len) != 0 || fsync(tmp_fd) != 0 ||
      fstat(tmp_fd, &new_st) != 0 ||
      !regular_inode_at(rf->dirfd, rf->base, rf->dev, rf->ino) ||
      renameat(rf->dirfd, tmp, rf->dirfd, rf->base) != 0) {
    close(tmp_fd);
    unlinkat(rf->dirfd, tmp, 0);
    return -1;
  }
  close(rf->fd);
  rf->fd = tmp_fd;
  rf->dev = new_st.st_dev;
  rf->ino = new_st.st_ino;
  return fsync(rf->dirfd) == 0 ? 0 : -1;
}

int tod_platform_reserved_read(tod_platform_reserved_file *rf,
                               size_t max_bytes, uint8_t **out_data, size_t *out_len)
{
  if (out_data)
    *out_data = NULL;
  if (out_len)
    *out_len = 0;
  if (!rf || rf->dirfd < 0 || !out_data || !out_len || max_bytes == 0 ||
      rf->parent_fd < 0 || !reserved_subdir_matches(rf) ||
      !regular_inode_at(rf->dirfd, rf->base, rf->dev, rf->ino))
    return -1;

  int rfd = openat(rf->dirfd, rf->base,
                   O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_NOCTTY | O_CLOEXEC);
  if (rfd < 0)
    return -1;
  struct stat rst;
  if (fstat(rfd, &rst) != 0 || !regular_inode(&rst, rf->dev, rf->ino) ||
      rst.st_size < 0 || (uint64_t)rst.st_size > max_bytes || !storage_fd(rfd)) {
    close(rfd);
    return -1;
  }
  size_t len = (size_t)rst.st_size;
  uint8_t *data = read_buffer_fd(rfd, len, true);
  if (close(rfd) != 0 || !data) {
    free(data);
    return -1;
  }
  *out_data = data;
  *out_len = len;
  return 0;
}

int tod_platform_reserved_cleanup(tod_platform_reserved_file *rf)
{
  if (!rf)
    return 0;

  int rc = 0;
  struct stat fst, after;
  if (rf->fd < 0 || rf->dirfd < 0 || rf->parent_fd < 0 || !reserved_subdir_matches(rf) ||
      fstat(rf->fd, &fst) != 0 || !regular_inode(&fst, rf->dev, rf->ino) ||
      fst.st_nlink != 1 || !regular_inode_at(rf->dirfd, rf->base, rf->dev, rf->ino) ||
      unlinkat(rf->dirfd, rf->base, 0) != 0 || fstat(rf->fd, &after) != 0 ||
      after.st_nlink != 0)
    rc = -1;
  if (rf->fd >= 0 && close(rf->fd) != 0)
    rc = -1;
  if (rf->parent_fd >= 0 &&
      (!reserved_subdir_matches(rf) || unlinkat(rf->parent_fd, rf->subdir, AT_REMOVEDIR) != 0))
    rc = -1;
  if (rf->dirfd >= 0 && close(rf->dirfd) != 0)
    rc = -1;
  if (rf->parent_fd >= 0 && close(rf->parent_fd) != 0)
    rc = -1;
  free(rf);
  return rc;
}
