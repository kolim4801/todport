/* SPDX-License-Identifier: GPL-3.0-or-later */
/* test_render — L0-3 render gate: scene-list determinism and bounded-drop
 * accounting, reference-rasterizer overwrite/clip semantics, and the
 * presenter (GLES2 with AUTO fallback to software, same draw list)
 * rasterizing the deterministic test pattern bit-exact against the pure-C
 * oracle at 640x480 and 800x600. Headless by default (dummy video driver),
 * but an SDL_VIDEODRIVER set by the caller is respected: the L0-7 board
 * gate runs ctest with the real driver (e.g. SDL_VIDEODRIVER=kmsdrm) so
 * AUTO engages the GLES2 path and the bit-exact memcmp actually validates
 * accelerated rasterization on the VIM1S. */
#if !defined(__APPLE__)
#define _POSIX_C_SOURCE 200809L /* mkdtemp and setenv under -std=c11 */
#endif
#ifdef __APPLE__
#ifndef _DARWIN_C_SOURCE
#define _DARWIN_C_SOURCE
#endif
#endif

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <SDL2/SDL.h>

#include "core/core.h"
#include "platform/platform.h"
#include "render/canvas.h"
#include "render/render.h"
#include "render/world_view.h"

#define CHECK(cond) do { \
    if (!(cond)) { \
      fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
      return 1; \
    } \
  } while (0)

/* Largest presenter output the gates may see, twice — static, not stack
 * (VIM1S). Requested gate frames top out at 800x600, but real drivers can
 * map larger surfaces (the board wayland compositor gives 1024x768); Full HD
 * headroom. Untouched BSS pages cost no RSS. */
static uint8_t g_ref[1920 * 1080 * 4];
static uint8_t g_back[1920 * 1080 * 4];

/* Renders the test pattern through the requested presenter driver and
 * compares the readback bytes against the reference rasterizer. Bit-exact:
 * full memcmp, the FNV-1a/64 digests are reported for the log only. */
static int gate_resolution(int32_t w, int32_t h, tod_rdrv drv)
{
  tod_scene scene;
  tod_window win;
  tod_presenter pres;
  const char *env_drv = NULL; /* actual driver, queried after window init */
  size_t stride = (size_t)w * 4, bytes = stride * (size_t)h;
  uint64_t hash_ref, hash_back;
  size_t drawn;
  int rc = 1;

  tod_scene_test_pattern(&scene, w, h);
  if (scene.dropped != 0 || scene.count == 0 ||
      scene.count > TOD_SCENE_MAX_CMDS) {
    fprintf(stderr, "FAIL: pattern %dx%d: count=%zu dropped=%zu\n", w, h,
            scene.count, scene.dropped);
    return 1;
  }

  memset(g_ref, 0, bytes);
  drawn = tod_render_sw(&scene, g_ref, w, h, stride);
  if (drawn != scene.count) {
    fprintf(stderr, "FAIL: oracle drew %zu of %zu commands\n", drawn,
            scene.count);
    return 1;
  }
  hash_ref = tod_fnv1a64(g_ref, bytes);

  if (tod_window_init(&win, w, h, 0) != 0)
    return 1;
  if (tod_presenter_init(&pres, &win, drv) != 0)
    goto out_win;
  if (pres.w != w || pres.h != h) {
    const size_t pbytes = (size_t)pres.w * 4 * (size_t)pres.h;
    env_drv = SDL_GetCurrentVideoDriver();
    if (env_drv == NULL || strcmp(env_drv, "dummy") == 0 || pbytes == 0 ||
        pbytes > sizeof g_ref || pbytes > sizeof g_back) {
      fprintf(stderr, "FAIL: presenter output %dx%d != %dx%d\n", pres.w,
              pres.h, (int)w, (int)h);
      goto out_pres;
    }
    /* Real-driver board gate (L0-7): kmsdrm has no windowed mode, the GBM
     * surface clamps to the desktop mode. The pattern and the oracle are
     * pure functions of the size, so the bit-exact gate stays valid when
     * re-targeted to the presenter's actual output. */
    w = pres.w;
    h = pres.h;
    stride = (size_t)w * 4;
    bytes = pbytes;
    tod_scene_test_pattern(&scene, w, h);
    if (scene.dropped != 0 || scene.count == 0 ||
        scene.count > TOD_SCENE_MAX_CMDS) {
      fprintf(stderr, "FAIL: pattern %dx%d: count=%zu dropped=%zu\n", w, h,
              scene.count, scene.dropped);
      goto out_pres;
    }
    memset(g_ref, 0, bytes);
    drawn = tod_render_sw(&scene, g_ref, w, h, stride);
    if (drawn != scene.count) {
      fprintf(stderr, "FAIL: oracle drew %zu of %zu commands\n", drawn,
              scene.count);
      goto out_pres;
    }
    hash_ref = tod_fnv1a64(g_ref, bytes);
    fprintf(stderr,
            "note: real driver %s clamps output to %dx%d — gate at actual "
            "size\n",
            env_drv, (int)w, (int)h);
  }

  memset(g_back, 0, bytes);
  tod_presenter_draw(&pres, &scene);
  if (tod_presenter_readback(&pres, g_back, stride) != 0)
    goto out_pres;

  hash_back = tod_fnv1a64(g_back, bytes);
  if (hash_ref != hash_back || memcmp(g_ref, g_back, bytes) != 0) {
    size_t i, first = bytes;
    for (i = 0; i < bytes; i++)
      if (g_ref[i] != g_back[i]) {
        first = i;
        break;
      }
    fprintf(stderr,
            "FAIL: %dx%d driver %s not bit-exact: ref %016llx != back "
            "%016llx, first diff at byte %zu\n",
            (int)w, (int)h, tod_rdrv_name(drv),
            (unsigned long long)hash_ref, (unsigned long long)hash_back,
            first);
    goto out_pres;
  }
  printf("gate %dx%d %-8s bit-exact (fnv1a-64 %016llx, %zu cmds)\n", (int)w,
         (int)h, tod_rdrv_name(drv), (unsigned long long)hash_ref,
         scene.count);
  rc = 0;

out_pres:
  tod_presenter_shutdown(&pres);
out_win:
  tod_window_shutdown(&win);
  return rc;
}

static int check_display_modes(void)
{
  static const struct {
    const char *name;
    tod_display_mode mode;
  } aliases[] = {
    {"nearest", TOD_DISP_SHARP}, {"pixel", TOD_DISP_SHARP},
    {"smooth", TOD_DISP_LINEAR}, {"2x", TOD_DISP_SHARP2X},
    {"sharp-bilinear", TOD_DISP_SHARP2X}, {"scanlines", TOD_DISP_CRT},
    {"LiNeAr", TOD_DISP_LINEAR}, {"ShArP-BiLiNeAr", TOD_DISP_SHARP2X}
  };
  tod_display_mode mode = TOD_DISP_COUNT;

  for (int i = 0; i < TOD_DISP_COUNT; ++i) {
    tod_display_mode expected = (tod_display_mode)i;
    CHECK(tod_display_mode_parse(tod_display_mode_name(expected), &mode));
    CHECK(mode == expected);
  }
  for (size_t i = 0; i < sizeof aliases / sizeof aliases[0]; ++i) {
    CHECK(tod_display_mode_parse(aliases[i].name, &mode));
    CHECK(mode == aliases[i].mode);
  }
  mode = TOD_DISP_COUNT;
  CHECK(!tod_display_mode_parse("unknown", &mode));
  CHECK(!tod_display_mode_parse("", &mode));
  CHECK(!tod_display_mode_parse(NULL, &mode));
  CHECK(!tod_display_mode_parse("sharp", NULL));
  CHECK(mode == TOD_DISP_COUNT);
  return 0;
}

static uint32_t read_be32(const uint8_t *p)
{
  return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 |
         (uint32_t)p[2] << 8 | p[3];
}

static int check_png(void)
{
  enum { W = 5, H = 3, ROW = W * 4, RAW = H * (ROW + 1) };
  static const uint8_t signature[] = {137, 80, 78, 71, 13, 10, 26, 10};
  uint8_t rgba[H * ROW], png[256], zlib[2 + 5 + RAW + 4];
  size_t png_size = 0, zlib_size = 0;
  size_t pos = sizeof signature;
  bool iend = false, read_ok = false, exclusive = false;
  char dir[] = TOD_TEST_TMP_DIR "/test-render-XXXXXX";
  char path[sizeof dir + sizeof "/screenshot.png" - 1];

  for (size_t i = 0; i < sizeof rgba; ++i)
    rgba[i] = (uint8_t)(i * 13u);

  CHECK(mkdtemp(dir) != NULL);
  snprintf(path, sizeof path, "%s/screenshot.png", dir);
  if (tod_presenter_save_png(rgba, W, H, ROW, path) == 0) {
    exclusive = tod_presenter_save_png(rgba, W - 1, H, ROW, path) == -1 && errno == EEXIST;
    FILE *file = fopen(path, "rb");
    if (file) {
      png_size = fread(png, 1, sizeof png, file);
      read_ok = !ferror(file);
      if (fclose(file) != 0)
        read_ok = false;
    }
  }
  /* The writer may already have removed the path on a write failure. */
  int removed = remove(path);
  int dir_removed = rmdir(dir);
  CHECK(exclusive);
  CHECK(read_ok);
  CHECK(removed == 0);
  CHECK(dir_removed == 0);

  CHECK(png_size >= pos + 12 + 13 && png_size < sizeof png);
  CHECK(memcmp(png, signature, sizeof signature) == 0);
  CHECK(read_be32(png + pos) == 13 && memcmp(png + pos + 4, "IHDR", 4) == 0);
  CHECK(read_be32(png + pos + 8) == W && read_be32(png + pos + 12) == H);
  CHECK(png[pos + 16] == 8 && png[pos + 17] == 6);
  pos += 12 + 13;

  /* Join the IDAT payloads before decoding their shared zlib stream. */
  while (png_size - pos >= 12) {
    uint32_t len = read_be32(png + pos);
    const uint8_t *type = png + pos + 4;
    CHECK(len <= png_size - pos - 12);
    pos += 12 + len;
    if (memcmp(type, "IDAT", 4) == 0) {
      CHECK(len <= sizeof zlib - zlib_size);
      memcpy(zlib + zlib_size, type + 4, len);
      zlib_size += len;
    } else if (memcmp(type, "IEND", 4) == 0) {
      CHECK(len == 0);
      iend = true;
      break;
    }
  }
  CHECK(iend && pos == png_size);

  /* This fixture fits in one final stored block. Each row uses filter 0. */
  CHECK(zlib_size == sizeof zlib);
  CHECK(zlib[0] == 0x78 && zlib[1] == 0x01);
  CHECK((zlib[2] & 7u) == 1);
  unsigned len = zlib[3] | (unsigned)zlib[4] << 8;
  unsigned nlen = zlib[5] | (unsigned)zlib[6] << 8;
  CHECK(len == RAW && (len ^ nlen) == 0xffffu);
  for (size_t y = 0; y < H; ++y) {
    const uint8_t *row = zlib + 7 + y * (ROW + 1);
    CHECK(row[0] == 0);
    CHECK(memcmp(row + 1, rgba + y * ROW, ROW) == 0);
  }
  return 0;
}

static int check_presenter_modes(void)
{
  enum { W = 800, H = 600, STRIDE = W * 4 };
  tod_window win;
  tod_presenter pres;
  int rc = 1;

  /* Run after the caller-selected driver gates. Dummy keeps this check 1:1. */
  CHECK(setenv("SDL_VIDEODRIVER", "dummy", 1) == 0);
  CHECK(tod_window_init(&win, W, H, 0) == 0);
  if (tod_presenter_init(&pres, &win, TOD_RDRV_SW) != 0)
    goto out_win;
  if (pres.w != W || pres.h != H) {
    fprintf(stderr, "FAIL: presenter output %dx%d != %dx%d\n", pres.w, pres.h, W, H);
    goto out_pres;
  }
  tod_presenter_set_canvas(&pres, W, H);

  for (size_t y = 0; y < H; ++y) {
    for (size_t x = 0; x < W; ++x) {
      uint8_t *pixel = g_ref + y * STRIDE + x * 4;
      pixel[0] = (uint8_t)(x * 255 / (W - 1));
      pixel[1] = (uint8_t)(y * 255 / (H - 1));
      pixel[2] = (uint8_t)((x + y) * 255 / (W + H - 2));
      pixel[3] = 255;
    }
  }

  for (int i = 0; i < TOD_DISP_COUNT; ++i) {
    tod_display_mode mode = (tod_display_mode)i;
    tod_presenter_set_display(&pres, mode);
    if (tod_presenter_draw_rgba(&pres, g_ref, W, H, STRIDE) != 0 ||
        tod_presenter_readback(&pres, g_back, STRIDE) != 0) {
      fprintf(stderr, "FAIL: draw or readback in %s mode: %s\n",
              tod_display_mode_name(mode), SDL_GetError());
      goto out_pres;
    }
    if (mode == TOD_DISP_SHARP && memcmp(g_ref, g_back, H * STRIDE) != 0) {
      fprintf(stderr, "FAIL: sharp readback differs from the gradient\n");
      goto out_pres;
    }
  }
  tod_presenter_set_display(&pres, TOD_DISP_SHARP);
  tod_presenter_set_bloom(&pres, true);
  if (!tod_presenter_bloom(&pres)) goto out_pres;
  memset(g_ref, 0, H * STRIDE);
  for (int y = 288; y < 312; ++y) for (int x = 388; x < 412; ++x) {
    uint8_t *pixel = g_ref + (size_t)y * STRIDE + (size_t)x * 4;
    pixel[0] = 255; pixel[1] = 220; pixel[2] = 120;
  }
  if (tod_presenter_draw_rgba(&pres, g_ref, W, H, STRIDE) != 0 ||
      tod_presenter_readback(&pres, g_back, STRIDE) != 0 ||
      g_back[300 * STRIDE + 382 * 4] == 0) {
    fprintf(stderr, "FAIL: bloom did not brighten a neighboring pixel\n");
    goto out_pres;
  }
  memset(g_ref, 0, H * STRIDE);
  if (tod_presenter_draw_rgba(&pres, g_ref, W, H, STRIDE) != 0 ||
      tod_presenter_readback(&pres, g_back, STRIDE) != 0) goto out_pres;
  for (size_t i = 0; i < H * STRIDE; i += 4) {
    if (g_back[i] || g_back[i + 1] || g_back[i + 2]) {
      fprintf(stderr, "FAIL: bloom brightened a black frame\n");
      goto out_pres;
    }
  }
  rc = 0;

out_pres:
  tod_presenter_shutdown(&pres);
out_win:
  tod_window_shutdown(&win);
  return rc;
}

static int check_options_view(void)
{
  static tod_world_view wv;
  static tod_game game;
  tod_canvas canvas;
  static const struct {
    int w, h, first_y, autoloot_y, last_slot_y, bottom_y;
    int dec_x, inc_x, save_x, load_x, resume_x, quit_x;
  } layouts[] = {
    {320, 240, 32, 131, 197, 208, 103, 253, 137, 221,  65, 185},
    {640, 480, 40, 265, 415, 440, 369, 569, 453, 537, 381, 501},
    {800, 600, 77, 329, 489, 529, 449, 649, 533, 617, 461, 581}
  };

  CHECK(tod_world_view_init(&wv, NULL) == 0);
  tod_world_view_set_classic(&wv, true);
  CHECK(wv.classic_mode);
  tod_world_view_set_classic(&wv, false);
  CHECK(!wv.classic_mode);
  wv.show_options = true;
  wv.opt_state.slots[4].occupied = true;
  for (size_t i = 0; i < sizeof layouts / sizeof layouts[0]; ++i) {
    int w = layouts[i].w, h = layouts[i].h;
    const struct { int x, y, row; tod_wv_modal_hit hit; } cases[] = {
      {layouts[i].dec_x, layouts[i].first_y, 0, TOD_WV_MOD_OPT_DEC},
      {layouts[i].inc_x, layouts[i].first_y, 0, TOD_WV_MOD_OPT_INC},
      {layouts[i].inc_x, layouts[i].autoloot_y, TOD_OPT_AUTOLOOT, TOD_WV_MOD_OPT_INC},
      {layouts[i].save_x, layouts[i].last_slot_y, 4, TOD_WV_MOD_OPT_SAVE},
      {layouts[i].load_x, layouts[i].last_slot_y, 4, TOD_WV_MOD_OPT_LOAD},
      {layouts[i].resume_x, layouts[i].bottom_y, -1, TOD_WV_MOD_OPT_RESUME},
      {layouts[i].quit_x, layouts[i].bottom_y, -1, TOD_WV_MOD_OPT_QUIT},
      {layouts[i].quit_x, h - 8, -1, TOD_WV_MOD_BG}
    };
    CHECK(tod_canvas_init(&canvas, w, h) == 0);
    tod_game_init_synthetic(&game, 1, w, h);
    tod_world_view_render(&wv, &canvas, &game);
    for (size_t j = 0; j < sizeof cases / sizeof cases[0]; ++j) {
      int row = -2;
      CHECK(tod_world_view_modal_hit(&wv, &game, w, h, cases[j].x,
                                    cases[j].y, &row) == cases[j].hit);
      if (row != cases[j].row)
        fprintf(stderr, "Options %dx%d case %zu: row %d, expected %d\n",
                w, h, j, row, cases[j].row);
      CHECK(row == cases[j].row);
    }
    tod_canvas_free(&canvas);
  }
  wv.show_options = false;
  wv.prompt_state.connected_pads = 1;
  wv.opt_state.prompts_mode = TOD_PROMPTS_AUTO;
  CHECK(tod_canvas_init(&canvas, 800, 600) == 0);
  game.coop_players = 4;
  tod_world_view_render(&wv, &canvas, &game);
  size_t bytes = canvas.stride * canvas.h;
  uint64_t free_seats = tod_fnv1a64(canvas.rgba, bytes);
  for (int seat = 1; seat <= 3; ++seat) {
    wv.prompt_state.seat_owner[seat] = 1;
    tod_world_view_render(&wv, &canvas, &game);
    uint64_t occupied = tod_fnv1a64(canvas.rgba, bytes);
    CHECK(occupied != free_seats);
    wv.prompt_state.seat_owner[seat] = (int8_t)(seat == 1 ? 0 : seat);
    tod_world_view_render(&wv, &canvas, &game);
    CHECK(tod_fnv1a64(canvas.rgba, bytes) == occupied);
    wv.prompt_state.seat_owner[seat] = -1;
  }
  tod_canvas_free(&canvas);
  tod_world_view_shutdown(&wv);
  return 0;
}

static int check_background_scroll(void)
{
  static tod_world_view wv;
  static tod_game game;
  tod_canvas canvas;
  CHECK(tod_world_view_init(&wv, NULL) == 0);
  tod_world_view_set_classic(&wv, true);
  CHECK(tod_canvas_init(&canvas, 320, 240) == 0);
  tod_game_init_synthetic(&game, 1, 320, 240);
  game.level_loaded = true;
  static const int moves[][2] = {{200, 200}, {-200, -200}, {200, -200}, {-200, 200}};
  for (size_t i = 0; i < sizeof moves / sizeof moves[0]; ++i) {
    game.cam_x = game.cam_y = 0;
    wv.bg_valid = false;
    tod_world_view_render(&wv, &canvas, &game);
    CHECK(wv.bg_valid);
    int32_t old_x = wv.bg_cam_x, old_y = wv.bg_cam_y;
    game.cam_x = moves[i][0]; game.cam_y = moves[i][1];
    tod_world_view_render(&wv, &canvas, &game);
    CHECK(wv.bg_cam_x != old_x && wv.bg_cam_y != old_y);
    size_t bytes = wv.bg_cache.stride * (size_t)wv.bg_cache.h;
    uint8_t *copy = malloc(bytes);
    CHECK(copy);
    memcpy(copy, wv.bg_cache.rgba, bytes);
    wv.bg_valid = false;
    tod_world_view_render(&wv, &canvas, &game);
    int same = memcmp(copy, wv.bg_cache.rgba, bytes) == 0;
    free(copy);
    CHECK(same);
  }
  tod_canvas_free(&canvas);
  tod_world_view_shutdown(&wv);
  tod_game_shutdown(&game);
  return 0;
}

static int check_s8_spans(void)
{
  uint8_t pixels[5 * 4 * 4] = {0}, a[7 * 6 * 4], b[sizeof a];
  uint16_t mins[] = {5, 1, 0, 3}, maxs[] = {0, 4, 5, 4};
  for (size_t y = 1; y < 4; ++y)
    for (size_t x = mins[y]; x < maxs[y]; ++x) {
      uint8_t *p = pixels + (y * 5 + x) * 4;
      p[0] = (uint8_t)(x * 37); p[1] = (uint8_t)(y * 51);
      p[2] = 123; p[3] = (uint8_t)((x + y) % 3 == 0 ? 255 : 103);
    }
  tod_s8_image img = {.width = 5, .height = 4, .rgba = pixels,
                      .rgba_size = sizeof pixels, .row_min_x = mins, .row_max_x = maxs};
  tod_canvas ca = {.w = 7, .h = 6, .stride = 28, .rgba = a};
  tod_canvas cb = {.w = 7, .h = 6, .stride = 28, .rgba = b};
  for (int y = -3; y <= 5; ++y) for (int x = -4; x <= 6; ++x)
    for (int mode = 0; mode < 4; ++mode) {
      memset(a, 91, sizeof a); memcpy(b, a, sizeof a);
      if (mode == 3) {
        tod_canvas_blit_s8_alpha(&ca, x, y, &img, 117, 200, 255, 91);
        tod_canvas_blit_rgba_alpha(&cb, x, y, pixels, 5, 4, 20, 117, 200, 255, 91);
      } else {
        uint8_t tint = mode == 2 ? 137 : 255;
        tod_canvas_blit_s8(&ca, x, y, &img, mode == 1, tint, 255, 255);
        tod_canvas_blit_rgba(&cb, x, y, pixels, 5, 4, 20, mode == 1, tint, 255, 255);
      }
      CHECK(memcmp(a, b, sizeof a) == 0);
    }
  return 0;
}

int main(void)
{
  tod_scene a, b;
  size_t i;

  /* headless default, caller override for the board gate (see header) */
  if (getenv("SDL_VIDEODRIVER") == NULL)
    setenv("SDL_VIDEODRIVER", "dummy", 1);

  CHECK(strcmp(tod_render_component(), "render") == 0);
  CHECK(check_options_view() == 0);
  CHECK(check_background_scroll() == 0);
  CHECK(check_s8_spans() == 0);

  /* bounded list: overflow drops are counted, never overwritten */
  tod_scene_init(&a);
  for (i = 0; i < TOD_SCENE_MAX_CMDS + 5; i++)
    tod_scene_fill(&a, 0, 0, 1, 1, 1, 2, 3, 255);
  CHECK(a.count == TOD_SCENE_MAX_CMDS);
  CHECK(a.dropped == 5);

  /* determinism: same (w, h) -> identical command bytes */
  tod_scene_test_pattern(&a, 640, 480);
  tod_scene_test_pattern(&b, 640, 480);
  CHECK(a.count == b.count && a.dropped == 0 && b.dropped == 0);
  CHECK(memcmp(a.cmds, b.cmds, a.count * sizeof a.cmds[0]) == 0);

  /* degenerate canvases (regression: modulo-zero at tiny widths, gate
   * 2026-11-17): pattern stays pure and in-bounds, oracle stays inside
   * stride*h and draws exactly the nonzero-size commands */
  {
    static const int32_t sizes[][2] = { {1, 1}, {29, 11}, {3, 3}, {31, 240} };
    static uint8_t small[64 * 256 * 4]; /* canary buffer, largest case 31x240 */
    size_t k;

    for (k = 0; k < sizeof sizes / sizeof sizes[0]; k++) {
      const int32_t w = sizes[k][0], h = sizes[k][1];
      const size_t stride = (size_t)w * 4, bytes = stride * (size_t)h;
      size_t nonzero = 0, drawn, c;
      int ok = 1;

      tod_scene_test_pattern(&a, w, h);
      tod_scene_test_pattern(&b, w, h);
      CHECK(a.dropped == 0);
      CHECK(memcmp(a.cmds, b.cmds, a.count * sizeof a.cmds[0]) == 0);
      for (c = 0; c < a.count; c++)
        if (a.cmds[c].w != 0 && a.cmds[c].h != 0)
          nonzero++;
      memset(small, 0xcc, sizeof small);
      drawn = tod_render_sw(&a, small, w, h, stride);
      CHECK(drawn == nonzero);
      for (c = bytes; c < sizeof small; c++)
        if (small[c] != 0xcc) {
          ok = 0;
          break;
        }
      CHECK(ok); /* oracle never writes past stride*h */
    }
  }

  /* oracle semantics: submission-order overwrite and integer clipping */
  {
    uint8_t px[4 * 4 * 4];
    const uint8_t *p;
    size_t drawn;

    memset(px, 0xaa, sizeof px);
    tod_scene_init(&a);
    tod_scene_fill(&a, -2, -2, 3, 3, 0, 255, 0, 255); /* clips to (0,0) */
    tod_scene_fill(&a, 0, 0, 4, 4, 255, 0, 0, 255);   /* full overwrite */
    tod_scene_fill(&a, 1, 1, 2, 2, 0, 0, 255, 255);   /* blue centre */
    drawn = tod_render_sw(&a, px, 4, 4, 4 * 4);
    CHECK(drawn == 3);
    p = &px[(0 * 4 + 0) * 4];
    CHECK(p[0] == 255 && p[1] == 0 && p[2] == 0 && p[3] == 255);
    p = &px[(1 * 4 + 1) * 4];
    CHECK(p[0] == 0 && p[1] == 0 && p[2] == 255 && p[3] == 255);
    p = &px[(3 * 4 + 3) * 4];
    CHECK(p[0] == 255 && p[1] == 0 && p[2] == 0 && p[3] == 255);

    /* huge dimensions clip like the SDL path (gate 2026-11-17): a
     * UINT32_MAX-sized rect from (-1,-1) covers exactly the canvas */
    memset(px, 0, sizeof px);
    tod_scene_init(&a);
    tod_scene_fill(&a, -1, -1, 0xffffffffu, 0xffffffffu, 9, 8, 7, 255);
    CHECK(tod_render_sw(&a, px, 4, 4, 4 * 4) == 1);
    for (i = 0; i < sizeof px; i++)
      CHECK(px[i] == ((i & 3) == 0 ? 9 : (i & 3) == 1 ? 8
                                        : (i & 3) == 2 ? 7 : 255));
  }

  /* the L0-3 gate: 640x480 and 800x600, AUTO (GLES2->software fallback) and
   * the forced software path, each bit-exact against the oracle */
  CHECK(gate_resolution(640, 480, TOD_RDRV_AUTO) == 0);
  CHECK(gate_resolution(640, 480, TOD_RDRV_SW) == 0);
  CHECK(gate_resolution(800, 600, TOD_RDRV_AUTO) == 0);
  CHECK(gate_resolution(800, 600, TOD_RDRV_SW) == 0);
  CHECK(check_display_modes() == 0);
  CHECK(check_png() == 0);
  CHECK(check_presenter_modes() == 0);

  /* canvas alpha scale and cast shadow dedup */
  {
    tod_canvas c;
    CHECK(tod_canvas_init(&c, 32, 32) == 0);
    tod_canvas_clear(&c, 200, 100, 50, 255);
    uint8_t white[4 * 4] = {
      255, 255, 255, 255, 255, 255, 255, 255,
      255, 255, 255, 255, 255, 255, 255, 255
    };
    tod_canvas_blit_rgba_alpha(&c, 2, 2, white, 2, 2, 8, 128, 255, 255, 255);
    const uint8_t *p = &c.rgba[(2u * 32u + 2u) * 4u];
    CHECK(p[0] > 215 && p[0] < 240 && p[1] > 160 && p[1] < 195);

    /* Shadow projects sheared pixels uniformly once even if multiple source rows map to same cell */
    tod_canvas_clear(&c, 200, 200, 200, 255);
    uint8_t col_bar[1 * 20 * 4];
    for (size_t k = 0; k < 20; k++) {
      col_bar[k * 4 + 0] = 255;
      col_bar[k * 4 + 1] = 255;
      col_bar[k * 4 + 2] = 255;
      col_bar[k * 4 + 3] = 255;
    }
    tod_s8_image simg = {.width = 1, .height = 20, .rgba = col_bar, .rgba_size = sizeof col_bar};
    tod_canvas_blit_shadow(&c, 20, 24, &simg, 20, 4);
    const uint8_t *foot_px = &c.rgba[(24u * 32u + 20u) * 4u];
    const uint8_t *shear_px = &c.rgba[(20u * 32u + 11u) * 4u];
    CHECK(foot_px[0] > 95 && foot_px[0] < 125);
    CHECK(shear_px[0] > 95 && shear_px[0] < 125);
    tod_canvas_free(&c);
  }

  printf("render: all gates passed\n");
  return 0;
}
