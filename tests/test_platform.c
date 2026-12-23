/* SPDX-License-Identifier: GPL-3.0-or-later */
/* test_platform -- L0-2 platform gate: settings INI reader (sections, trim,
 * comments, duplicates, oversize rejection, unreadable files), logging sink
 * and level filter, fixed-tick accumulator determinism + catch-up clamp,
 * and the SDL2 window via the dummy video driver (headless ctest, both
 * Release and ASan). */
#if !defined(__APPLE__)
#define _POSIX_C_SOURCE 200112L /* setenv under -std=c11 */
#endif
#ifdef __APPLE__
#ifndef _DARWIN_C_SOURCE
#define _DARWIN_C_SOURCE
#endif
#endif

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <SDL.h>

#include "core/core.h"
#include "platform/platform.h"

#define CHECK(cond) do { \
    if (!(cond)) { \
      fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
      return 1; \
    } \
  } while (0)

#ifdef __APPLE__
#define PAD_DEV_OK(ev) ((ev).device == 7 || (ev).device == 0xFFFFFFFFu)
#else
#define PAD_DEV_OK(ev) ((ev).device == 7)
#endif

static int write_file(const char *path, const char *content)
{
  FILE *f = fopen(path, "wb");
  if (!f)
    return -1;
  fputs(content, f);
  fclose(f);
  return 0;
}

static int file_contains(const char *path, const char *needle)
{
  FILE *f = fopen(path, "rb");
  char buf[4096];
  int found = 0;
  size_t n;

  if (!f)
    return 0;
  while (!found && (n = fread(buf, 1, sizeof buf - 1, f)) > 0) {
    buf[n] = '\0';
    found = strstr(buf, needle) != NULL;
  }
  fclose(f);
  return found;
}

static int test_settings(void)
{
  static const char body[] =
    "; leading comment\n"
    "# second comment style\n"
    "bare = 1\n"
    "[video]\n"
    "width = 800\n"
    "height=600\n"
    "  fullscreen = 1  \n"
    "\n"
    "[tick]\n"
    "hz = 60\n"
    "[video]\n"
    "width = 1024\n"
    "[odd]\n"
    "novalue =\n"
    "noequals\n";
  static const char oversize[] =
    "[bad]\n"
    "k = 0000000000000000000000000000000000000000000000000000000000000000000"
    "0000000000000000000000000000000000000000000000000000000000000000000000"
    "0000000000000000000000000000000000000000000000000000000000000\n";
  tod_settings s;

  CHECK(write_file("test_settings.ini", body) == 0);
  CHECK(tod_settings_load(&s, "test_settings.ini") == 0);
  CHECK(s.skipped == 1); /* the line without '=' */
  CHECK(s.count == 6); /* dup video.width overwrites its slot */
  CHECK(strcmp(tod_settings_get(&s, "bare", "x"), "1") == 0);
  CHECK(strcmp(tod_settings_get(&s, "video.width", "x"), "1024") == 0); /* dup: last wins */
  CHECK(strcmp(tod_settings_get(&s, "video.height", "x"), "600") == 0);
  CHECK(strcmp(tod_settings_get(&s, "video.fullscreen", "0"), "1") == 0);
  CHECK(tod_settings_get_long(&s, "tick.hz", 0) == 60);
  CHECK(strcmp(tod_settings_get(&s, "odd.novalue", "x"), "") == 0);
  CHECK(strcmp(tod_settings_get(&s, "missing.key", "fallback"), "fallback") == 0);
  CHECK(tod_settings_get_long(&s, "missing.key", 42) == 42);
  CHECK(tod_settings_get_long(&s, "odd.novalue", 7) == 7); /* empty -> default */

  CHECK(write_file("test_settings_big.ini", oversize) == 0);
  CHECK(tod_settings_load(&s, "test_settings_big.ini") == 0);
  CHECK(s.skipped == 1); /* value longer than TOD_SETTINGS_VALUE_MAX */
  CHECK(tod_settings_get(&s, "bad.k", NULL) == NULL);

  CHECK(tod_settings_load(&s, "test_settings_missing.ini") == -1);

  { /* overlong physical line: dropped whole, continuation must not parse */
    char big[700];
    memset(big, 'x', sizeof big);
    big[0] = '#';
    memcpy(big + 600, "\n[after]\nwidth = 5\n", 20); /* 19 chars + NUL */
    CHECK(write_file("test_settings_long.ini", big) == 0);
    CHECK(tod_settings_load(&s, "test_settings_long.ini") == 0);
    CHECK(s.skipped == 1);
    CHECK(s.count == 1);
    CHECK(tod_settings_get_long(&s, "after.width", 0) == 5);
    CHECK(tod_settings_get(&s, big, NULL) == NULL); /* no fragment leakage */
  }
  return 0;
}

static int test_logging(void)
{
  FILE *f;

  tod_log_set_sink(NULL);
  tod_log_set_level(TOD_LOG_DEBUG);
  CHECK(strcmp(tod_log_level_name(TOD_LOG_WARN), "WARN") == 0);

  f = fopen("test_log_all.txt", "w");
  CHECK(f != NULL);
  tod_log_set_sink(f);
  tod_log(TOD_LOG_DEBUG, "dbg %d", 1);
  tod_log(TOD_LOG_ERROR, "err");
  tod_log_set_sink(NULL);
  CHECK(fclose(f) == 0);
  CHECK(file_contains("test_log_all.txt", "DEBUG dbg 1"));
  CHECK(file_contains("test_log_all.txt", "ERROR err"));

  f = fopen("test_log_warn.txt", "w");
  CHECK(f != NULL);
  tod_log_set_sink(f);
  tod_log_set_level(TOD_LOG_WARN);
  tod_log(TOD_LOG_INFO, "filtered out");  /* below level: must not appear */
  tod_log(TOD_LOG_WARN, "kept");
  tod_log_set_sink(NULL);
  CHECK(fclose(f) == 0);
  CHECK(!file_contains("test_log_warn.txt", "filtered out"));
  CHECK(file_contains("test_log_warn.txt", "WARN  kept")); /* %-5s pad */

  tod_log_set_level(TOD_LOG_INFO);
  return 0;
}

static int test_tickclock(void)
{
  tod_tickclock a, b;
  uint32_t out_a[8], out_b[8];
  size_t i;

  tod_tickclock_init(&a, 30, 5);
  CHECK(a.dt_ns == 33333333ULL); /* rounded 1e9/30 */
  CHECK(a.max_catchup == 5);
  CHECK(a.total_ticks == 0);

  /* zero/short frames emit nothing but accumulate */
  CHECK(tod_tickclock_advance(&a, 0) == 0);
  CHECK(tod_tickclock_advance(&a, a.dt_ns - 1) == 0);
  CHECK(a.accumulator_ns == a.dt_ns - 1);
  CHECK(tod_tickclock_advance(&a, 1) == 1); /* exact boundary */
  CHECK(a.accumulator_ns == 0);
  CHECK(a.total_ticks == 1);

  /* stalled frame: clamp to max_catchup, debt discarded, no spiral */
  CHECK(tod_tickclock_advance(&a, 60ULL * a.dt_ns) == 5);
  CHECK(a.accumulator_ns == 0);
  CHECK(a.total_ticks == 6);

  /* identical input sequences -> identical output sequences (D-005 base) */
  tod_tickclock_init(&a, 30, 5);
  tod_tickclock_init(&b, 30, 5);
  {
    static const uint64_t frames[8] = {
      0, 1, 16666666, 16666667, 33333333, 1000000000, 5, 33333329,
    };
    for (i = 0; i < 8; i++) {
      out_a[i] = tod_tickclock_advance(&a, frames[i]);
      out_b[i] = tod_tickclock_advance(&b, frames[i]);
    }
  }
  CHECK(a.total_ticks == b.total_ticks);
  CHECK(a.accumulator_ns == b.accumulator_ns);
  for (i = 0; i < 8; i++)
    CHECK(out_a[i] == out_b[i]);

  /* degenerate config rejected as no-op */
  tod_tickclock_init(&b, 0, 5);
  CHECK(b.dt_ns == 0);
  CHECK(tod_tickclock_advance(&b, 1000000000ULL) == 0);
  return 0;
}

static int test_window(void)
{
  tod_window w;

  /* headless ctest: the SDL dummy driver needs no display server */
  setenv("SDL_VIDEODRIVER", "dummy", 1);
  CHECK(tod_window_init(&w, 640, 480, 0) == 0);
  CHECK(w.window != NULL && w.width == 640 && w.height == 480);
  CHECK(tod_window_pump_events() == 0);
  tod_window_shutdown(&w);
  CHECK(w.window == NULL);

  CHECK(tod_window_init(&w, 800, 600, 1) == 0); /* fullscreen flag path */
  tod_window_shutdown(&w);
  return 0;
}

static int poll_without_pad_hotplug(tod_event *ev)
{
  while (tod_event_poll(ev)) {
    if (ev->type != TOD_EV_PAD_ADDED && ev->type != TOD_EV_PAD_REMOVED)
      return 1;
  }
  return 0;
}

/* L0-4 neutral-event translation: pushed SDL events (keys, real mouse,
 * touch, controller) map 1:1 into the tod_event ring; mouse events
 * synthesised from touch (SDL_TOUCH_MOUSEID) are filtered here so touch
 * reaches input only as TOD_EV_TOUCH (D-003a). */
static int test_event_translation(void)
{
  SDL_Event e;
  tod_event ev;
  tod_window w;

  setenv("SDL_VIDEODRIVER", "dummy", 1);
  CHECK(tod_window_init(&w, 320, 240, 0) == 0);
  /* Keep host controllers from adding events during the translation test. */
  SDL_GameControllerEventState(SDL_IGNORE);
  /* drain window-creation events (incl. focus) so the asserted sequence
     below starts from an empty ring and queue */
  CHECK(tod_window_pump_events() == 0);
  {
    tod_event drain;
    while (tod_event_poll(&drain))
      ;
  }

  memset(&e, 0, sizeof e);
  e.type = SDL_KEYDOWN;
  e.key.keysym.sym = SDLK_w;
  SDL_PushEvent(&e);
  e.type = SDL_KEYUP;
  SDL_PushEvent(&e);
  memset(&e, 0, sizeof e);
  e.type = SDL_MOUSEBUTTONDOWN;
  e.button.which = SDL_TOUCH_MOUSEID; /* synthetic touch mouse */
  e.button.button = 1;
  e.button.x = 10;
  e.button.y = 20;
  SDL_PushEvent(&e);
  memset(&e, 0, sizeof e);
  e.type = SDL_MOUSEBUTTONDOWN;
  e.button.which = 0; /* real mouse */
  e.button.button = 3;
  e.button.x = 30;
  e.button.y = 40;
  SDL_PushEvent(&e);
  memset(&e, 0, sizeof e);
  e.type = SDL_MOUSEMOTION;
  e.motion.which = 0;
  e.motion.x = 50;
  e.motion.y = 60;
  SDL_PushEvent(&e);
  memset(&e, 0, sizeof e);
  e.type = SDL_FINGERDOWN;
  e.tfinger.touchId = 1;
  e.tfinger.fingerId = 0;
  e.tfinger.x = 0.25f;
  e.tfinger.y = 0.75f;
  SDL_PushEvent(&e);
  /* Queue already-translated SDL controller events directly. */
  memset(&e, 0, sizeof e);
  e.type = SDL_CONTROLLERBUTTONDOWN;
  e.cbutton.which = 7;
  e.cbutton.button = 0;
  CHECK(SDL_PeepEvents(&e, 1, SDL_ADDEVENT, 0, 0) == 1);
  memset(&e, 0, sizeof e);
  e.type = SDL_CONTROLLERAXISMOTION;
  e.caxis.which = 7;
  e.caxis.axis = 1;
  e.caxis.value = -20000;
  CHECK(SDL_PeepEvents(&e, 1, SDL_ADDEVENT, 0, 0) == 1);
  e.type = SDL_QUIT;
  SDL_PushEvent(&e);

  CHECK(tod_window_pump_events() == 1); /* SDL_QUIT still quits */

  CHECK(tod_event_poll(&ev) == 1);
  CHECK(ev.type == TOD_EV_KEY && ev.down == 1 && ev.code == TOD_KEY_W);
  CHECK(tod_event_poll(&ev) == 1);
  CHECK(ev.type == TOD_EV_KEY && ev.down == 0 && ev.code == TOD_KEY_W);
  CHECK(tod_event_poll(&ev) == 1); /* the synthetic touch mouse was dropped */
  CHECK(ev.type == TOD_EV_MOUSE_BUTTON && ev.device == 0);
  CHECK(ev.code == 3 && ev.down == 1 && ev.x == 30 && ev.y == 40);
  CHECK(tod_event_poll(&ev) == 1);
  CHECK(ev.type == TOD_EV_MOUSE_MOTION && ev.x == 50 && ev.y == 60);
  CHECK(poll_without_pad_hotplug(&ev) == 1);
  CHECK(ev.type == TOD_EV_TOUCH && ev.down == 1);
  CHECK(ev.touch_device_id == 1 && ev.touch_finger_id == 0);
  CHECK(ev.fx == 0.25f && ev.fy == 0.75f);
  CHECK(poll_without_pad_hotplug(&ev) == 1);
  CHECK(ev.type == TOD_EV_PAD_BUTTON && PAD_DEV_OK(ev));
  CHECK(ev.code == 0 && ev.down == 1);
  CHECK(poll_without_pad_hotplug(&ev) == 1);
  CHECK(ev.type == TOD_EV_PAD_AXIS && PAD_DEV_OK(ev));
  CHECK(ev.code == 1 && ev.value == -20000);
  CHECK(poll_without_pad_hotplug(&ev) == 0); /* ring drained */

  tod_window_shutdown(&w);
  return 0;
}

int main(void)
{
  CHECK(test_settings() == 0);
  CHECK(test_logging() == 0);
  CHECK(test_tickclock() == 0);
  CHECK(test_window() == 0); /* SDL last: init/quit owns the process */
  CHECK(test_event_translation() == 0);
  return 0;
}
