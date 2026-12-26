/* SPDX-License-Identifier: GPL-3.0-or-later */
/* platform: SDL2/window/audio devices, filesystem and monotonic clock
 * adapters (ARCHITECTURE.md). L0-2: logging, settings INI reader, monotonic
 * clock, sleep helper and the SDL2 window (headless-safe via the SDL dummy
 * video driver). SDL types never leak past this header. */
#ifndef TOD_PLATFORM_H
#define TOD_PLATFORM_H

#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>
#include <stdint.h>

/* Component id as listed in ARCHITECTURE.md / tod_components(). */
const char *tod_platform_component(void);

typedef struct tod_mutex tod_mutex;
tod_mutex *tod_mutex_create(void);
void tod_mutex_destroy(tod_mutex *m);
bool tod_mutex_lock(tod_mutex *m);
void tod_mutex_unlock(tod_mutex *m);

typedef enum tod_platform_open_status {
  TOD_PLATFORM_OPEN_OK = 0,
  TOD_PLATFORM_OPEN_IO,
  TOD_PLATFORM_OPEN_NOT_REGULAR
} tod_platform_open_status;

/* Linux x86_64/ARM64 target: pins the inode with O_PATH, verifies S_ISREG,
 * rejects kernel/virtual control pseudo-filesystems (procfs, sysfs, cgroup,
 * cgroup2, debugfs, tracefs, securityfs, configfs, etc.) via fstatfs before
 * reopening through /proc/self/fd, keeps O_NONBLOCK set on fd, and
 * re-verifies S_ISREG and (st_dev, st_ino). Fails
 * closed with TOD_PLATFORM_OPEN_IO if /proc/self/fd is unavailable. */
tod_platform_open_status tod_platform_open_regular_ro(const char *path,
                                                     FILE **out_fp,
                                                     uint64_t *out_size);
bool tod_platform_sha256_file(const char *path, uint8_t out[32]);
/* Fill out[0..len-1] via kernel CSPRNG APIs (getrandom or arc4random_buf).
 * Fails closed without falling back to /dev/urandom nodes or weak sources. */
bool tod_platform_random_bytes(void *out, size_t len);

/* Return true for a directory in /tmp or when validation fails. */
bool tod_platform_dir_in_tmp(const char *dir_path);
bool tod_platform_path_in_tmp(const char *file_path);
int tod_platform_write_atomic(const char *path, const void *data, size_t len);
/* On success, the caller owns *out_data and must free it. */
int tod_platform_read_file(const char *path, size_t max_bytes,
                           uint8_t **out_data, size_t *out_len);

typedef struct tod_platform_reserved_file tod_platform_reserved_file;
tod_platform_reserved_file *tod_platform_reserve_temp(const char *const *dirs,
                                                      size_t dir_count,
                                                      const char *prefix);
const char *tod_platform_reserved_path(const tod_platform_reserved_file *rf);
int tod_platform_reserved_write(tod_platform_reserved_file *rf,
                                const void *data, size_t len);
int tod_platform_reserved_read(tod_platform_reserved_file *rf,
                               size_t max_bytes, uint8_t **out_data,
                               size_t *out_len);
int tod_platform_reserved_cleanup(tod_platform_reserved_file *rf);
typedef struct tod_platform_lock tod_platform_lock;
tod_platform_lock *tod_platform_lock_acquire(const char *lock_path);
void tod_platform_lock_release(tod_platform_lock *lk);
int tod_platform_ensure_dir(const char *dir_path);

/* --- Logging ---------------------------------------------------------- */
/* Single-threaded L0 engine: no log interlocking yet (revisit when threads
 * arrive with the audio mixer, L4). */
typedef enum {
  TOD_LOG_DEBUG = 0,
  TOD_LOG_INFO,
  TOD_LOG_WARN,
  TOD_LOG_ERROR,
} tod_log_level;

void tod_log_set_level(tod_log_level lvl);
void tod_log_set_sink(FILE *sink); /* NULL restores stderr */
void tod_log(tod_log_level lvl, const char *fmt, ...)
#if defined(__MINGW_PRINTF_FORMAT)
    __attribute__((format(__MINGW_PRINTF_FORMAT, 2, 3)))
#elif defined(__GNUC__)
    __attribute__((format(printf, 2, 3)))
#endif
    ;
const char *tod_log_level_name(tod_log_level lvl);

/* --- Monotonic clock / sleep ------------------------------------------ */
/* Nanoseconds on the monotonic clock. Adapter only — sim primitives receive
 * time injections from the loop (ARCHITECTURE.md core contract). */
uint64_t tod_now_ns(void);
void tod_sleep_ms(uint32_t ms);

/* --- Settings INI ------------------------------------------------------ */
/* Flattened "section.key" = value store; bounded, no dynamic allocation
 * (VIM1S budgets, D-006). Grammar: "[section]" headers, "key = value"
 * lines, full-line ';'/'#' comments, whitespace trimmed, empty values
 * allowed, bare keys before the first header stay unprefixed. Duplicate
 * keys: last one wins. Unknown keys are kept (forward compatibility). */
#define TOD_SETTINGS_MAX 64
#define TOD_SETTINGS_KEY_MAX 64   /* "section.key" incl. NUL */
#define TOD_SETTINGS_VALUE_MAX 192

typedef struct {
  char key[TOD_SETTINGS_KEY_MAX];
  char value[TOD_SETTINGS_VALUE_MAX];
} tod_setting;

typedef struct {
  tod_setting items[TOD_SETTINGS_MAX];
  size_t count;
  size_t skipped; /* malformed/oversized lines dropped by the last load */
} tod_settings;

void tod_settings_init(tod_settings *s);
/* 0 on success; -1 when the file cannot be opened. Malformed lines are
 * counted in s->skipped and logged as warnings, never fatal. */
int tod_settings_load(tod_settings *s, const char *path);
const char *tod_settings_get(const tod_settings *s, const char *key,
                             const char *def);
long tod_settings_get_long(const tod_settings *s, const char *key, long def);

/* --- Neutral events ------------------------------------------------------ */
/* SDL events are translated here into tod-neutral events and queued on a
 * fixed ring (D-006: no allocation); SDL types never leak past this header
 * (L0-4). Mouse events synthesised from a touchscreen (SDL_TOUCH_MOUSEID)
 * are dropped at this boundary — touch reaches the input layer exclusively
 * as TOD_EV_TOUCH so it can be confined to menus (D-003a, B-010). */
typedef enum {
  TOD_EV_KEY = 1,      /* down/up, .code = tod_key */
  TOD_EV_MOUSE_BUTTON, /* down/up, .code = 1 left / 2 middle / 3 right, x/y px */
  TOD_EV_MOUSE_MOTION, /* x/y px */
  TOD_EV_MOUSE_WHEEL,  /* .value = vertical clicks */
  TOD_EV_PAD_ADDED,    /* .device = instance id, .name set */
  TOD_EV_PAD_REMOVED,  /* .device = instance id */
  TOD_EV_PAD_BUTTON,   /* down/up, .device = id, .code = neutral pad button */
  TOD_EV_PAD_AXIS,     /* .device = id, .code = axis, .value = -32768..32767 */
  TOD_EV_TOUCH,        /* down/motion/up, fx/fy normalised 0..1, .device = touch id */
  TOD_EV_FOCUS,        /* .down = 1 focus gained, 0 lost: input resets on loss */
} tod_event_type;

/* Keyboard subset used by the default bindings; layout-dependent symbols
 * (WASD) map per SDL keycode. Unknown keys become TOD_KEY_UNKNOWN and never
 * match a binding. */
typedef enum {
  TOD_KEY_UNKNOWN = 0,
  TOD_KEY_UP, TOD_KEY_DOWN, TOD_KEY_LEFT, TOD_KEY_RIGHT,
  TOD_KEY_W, TOD_KEY_A, TOD_KEY_S, TOD_KEY_D, TOD_KEY_Q, TOD_KEY_E,
  TOD_KEY_RETURN, TOD_KEY_ESCAPE, TOD_KEY_SPACE, TOD_KEY_TAB,
  TOD_KEY_LSHIFT, TOD_KEY_1, TOD_KEY_2, TOD_KEY_3, TOD_KEY_4,
  TOD_KEY_G, TOD_KEY_H, TOD_KEY_I, TOD_KEY_J, TOD_KEY_K, TOD_KEY_O, TOD_KEY_P, TOD_KEY_U,
  TOD_KEY_F1, TOD_KEY_F5, TOD_KEY_F8, TOD_KEY_F9,
  TOD_KEY_RSHIFT, TOD_KEY_LALT, TOD_KEY_C, TOD_KEY_L, TOD_KEY_M, TOD_KEY_R, TOD_KEY_V, TOD_KEY_X,
  TOD_KEY_F11, TOD_KEY_F12,
  TOD_KEY_B, TOD_KEY_F, TOD_KEY_N, TOD_KEY_T, TOD_KEY_Y, TOD_KEY_5, TOD_KEY_6, TOD_KEY_7,
  TOD_KEY_RALT, TOD_KEY_F2, TOD_KEY_F3, TOD_KEY_F4,
  TOD_KEY_COUNT
} tod_key;

/* Neutral pad buttons — SDL controller order: 0 south, 1 east, 2 west,
 * 3 north, 4 back, 5 guide, 6 start, 7 lstick, 8 rstick, 9 lshoulder,
 * 10 rshoulder, 11 dpup, 12 dpdown, 13 dpleft, 14 dpright. */
#define TOD_PAD_BUTTONS 15

const char *tod_key_name(tod_key k);      /* NULL for unknown */
tod_key tod_key_from_name(const char *name);
const char *tod_pad_button_name(int b);   /* "south".."dpright"; NULL otherwise */
int tod_pad_button_from_name(const char *name);

typedef struct {
  uint8_t type;     /* tod_event_type */
  uint8_t down;     /* key/button/touch pressed (1) or released (0) */
  uint8_t motion;   /* TOD_EV_TOUCH: continuation of a contact, not a new one */
  uint8_t pad0;     /* unused, keeps the struct laid out identically everywhere */
  uint32_t device;  /* pad instance id / touch id; 0 for keyboard+mouse */
  int16_t code;     /* tod_key / mouse button 1-3 / pad button / axis index */
  int32_t x, y;     /* mouse position, pixels */
  int32_t value;    /* wheel clicks / axis value */
  float fx, fy;     /* touch position, normalised 0..1 */
  int64_t touch_device_id; /* full-width SDL touchId (TOD_EV_TOUCH only) */
  int64_t touch_finger_id; /* full-width SDL fingerId (TOD_EV_TOUCH only) */
  char name[24];    /* controller name, TOD_EV_PAD_ADDED only */
} tod_event;

/* Dequeues one translated event; returns 1, or 0 when the ring is empty.
 * Events beyond the ring capacity are dropped with a warning — input is
 * pumped every frame, so this only guards against a stalled consumer. */
int tod_event_poll(tod_event *ev);

/* Returns 1 when events were dropped since the last call (then resets the
 * flag): consumers resync fail-safe instead of trusting stale holds. */
int tod_event_overflow(void);

/* Instance ids of the currently open controllers (ground truth for the
 * input resync after event loss). Returns how many ids were written. */
size_t tod_event_pads(uint32_t *ids, size_t max);
/* Controller name for an open instance id, NULL when unknown. */
const char *tod_event_pad_name(uint32_t id);
void tod_platform_rumble(uint32_t device_id, uint16_t low_freq, uint16_t high_freq, uint32_t duration_ms);

/* --- SDL2 window -------------------------------------------------------- */
typedef struct {
  void *window; /* SDL_Window* — opaque handle */
  int width, height;
  bool fullscreen_exclusive;
} tod_window;

/* 0 on success, -1 on failure (logged via tod_log). Honours
 * SDL_VIDEODRIVER=dummy so ctest and board smoke runs stay headless. */
int tod_window_init(tod_window *w, int width, int height, int fullscreen);
void tod_window_shutdown(tod_window *w);
/* Pumps the SDL event queue, translates device events into the neutral ring
 * (controllers auto-open/close here — SDL_GameController stays platform
 * property) and returns 1 when a quit was requested. */
int tod_window_pump_events(void);
void tod_window_set_cursor_visible(bool visible);
void tod_window_set_fullscreen(tod_window *w, bool on);
void tod_window_set_fullscreen_mode(tod_window *w, bool exclusive);
bool tod_window_is_fullscreen(const tod_window *w);

#endif
