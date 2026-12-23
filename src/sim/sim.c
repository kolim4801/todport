/* SPDX-License-Identifier: GPL-3.0-or-later */
/* sim (L0-5): deterministic session core — seeded world RNG, canonical
 * per-tick input, FNV-1a/64 replay digest, synthetic input script.
 * L0-6: coop groundwork — shared-screen camera model, screen-boundary-guard
 * leash, HUD placement (§5.1–5.3). World/combat with L2+. */
#include <string.h>

#include "sim/sim.h"

const char *tod_sim_component(void)
{
  return "sim";
}

void tod_sim_init(tod_sim_state *st, uint64_t seed)
{
  st->tick = 0;
  tod_rng_seed(&st->rng, seed);
  st->px = 0;
  st->py = 0;
  st->hp = 100;
  st->spawns = 0;
  st->events = 0;
}

void tod_sim_tick(tod_sim_state *st, const tod_sim_input *in)
{
  uint32_t b = in->buttons[0]; /* seat 0 steers the party anchor (L0 model) */
  uint32_t dmg, n;

  /* movement: fixed-point steps, axis-independent so diagonals cost
   * nothing extra — placeholder kinematics, replaced by the L2 world */
  if (b & TOD_SIM_CMD_RIGHT)
    st->px += 1 << 16;
  if (b & TOD_SIM_CMD_LEFT)
    st->px -= 1 << 16;
  if (b & TOD_SIM_CMD_DOWN)
    st->py += 1 << 16;
  if (b & TOD_SIM_CMD_UP)
    st->py -= 1 << 16;
  st->px += in->aim_x >> 10; /* aim drift, quantised to whole fixed units */
  st->py += in->aim_y >> 10;

  /* attack: 1..4 damage off the world stream, floor at 0 */
  if (b & TOD_SIM_CMD_ATTACK) {
    dmg = (uint32_t)tod_rng_uniform_u64(&st->rng, 4) + 1u;
    st->hp = st->hp > dmg ? st->hp - dmg : 0u;
    st->events |= 1u << 0;
  }
  /* interact: spawn 1..3 actors off the world stream */
  if (b & TOD_SIM_CMD_INTERACT) {
    n = (uint32_t)tod_rng_uniform_u64(&st->rng, 3) + 1u;
    st->spawns += n;
    st->events |= 1u << 1;
  }
  /* seats 1..3 ride along this slice: their words are part of the record
   * and gain effect with the L0-6 coop layer — determinism does not wait
   * on gameplay meaning */
  st->tick++;
}

void tod_sim_hash(const tod_sim_state *st, tod_hasher *h)
{
  uint64_t rng_wire[TOD_RNG_STATE_WORDS];
  int i;

  tod_hasher_bytes(h, "TODSIM01", 8); /* domain tag + encoding version */
  tod_hasher_u64(h, st->tick);
  tod_rng_save(&st->rng, rng_wire);
  for (i = 0; i < TOD_RNG_STATE_WORDS; i++)
    tod_hasher_u64(h, rng_wire[i]);
  tod_hasher_u64(h, (uint64_t)st->px); /* two's-complement bits, fixed */
  tod_hasher_u64(h, (uint64_t)st->py);
  tod_hasher_u32(h, st->hp);
  tod_hasher_u32(h, st->spawns);
  tod_hasher_u64(h, st->events);
}

uint64_t tod_sim_digest(const tod_sim_state *st)
{
  tod_hasher h;

  tod_hasher_init(&h);
  tod_sim_hash(st, &h);
  return tod_hasher_digest(&h);
}

void tod_sim_script_init(tod_sim_script *sc, uint64_t seed)
{
  tod_rng_seed(&sc->rng, seed ^ TOD_SIM_SCRIPT_SEED_XOR);
}

void tod_sim_script_next(tod_sim_script *sc, tod_sim_input *out)
{
  int seat;

  for (seat = 0; seat < TOD_SIM_SEATS; seat++) {
    /* ~40% idle ticks, otherwise a command word over the six defined bits */
    if (tod_rng_uniform_u64(&sc->rng, 5) == 0)
      out->buttons[seat] = 0u;
    else
      out->buttons[seat] = (uint32_t)tod_rng_uniform_u64(
                               &sc->rng, TOD_SIM_CMD_INTERACT + 1u) &
                           (TOD_SIM_CMD_RIGHT | TOD_SIM_CMD_LEFT |
                            TOD_SIM_CMD_DOWN | TOD_SIM_CMD_UP |
                            TOD_SIM_CMD_ATTACK | TOD_SIM_CMD_INTERACT);
  }
  /* aim in [-32768, 32767] via a bias-free centered draw */
  out->aim_x = (int32_t)(tod_rng_uniform_u64(&sc->rng, 65536u) - 32768u);
  out->aim_y = (int32_t)(tod_rng_uniform_u64(&sc->rng, 65536u) - 32768u);
  /* L0-6 camera words stay zero in scripted runs: replays never gesture
   * for the camera, and the record is fully defined (no stale bits) */
  out->cam_request = 0u;
  out->cam_accept = 0u;
}

/* --- Coop groundwork (L0-6) --------------------------------------------- */

/* Fixed-point helpers: everything below is int64 16.16, matching px/py. */
#define TOD_COOP_FP_SHIFT 16

static int tod_coop_guarded(const tod_coop_state *st, int seat)
{
  return (st->hero[seat].flags & TOD_COOP_GUARDED) == TOD_COOP_GUARDED;
}

/* Lowest connected seat with an eligible deployed hero, -1 if none (§5.1). */
static int tod_coop_lowest_eligible(const tod_coop_state *st)
{
  int seat;

  for (seat = 0; seat < TOD_SIM_SEATS; seat++)
    if (tod_coop_guarded(st, seat))
      return seat;
  return -1;
}

void tod_coop_view_for_canvas(tod_sim_rect *view, int32_t canvas_w,
                              int32_t canvas_h)
{
  /* canvases below the strip (or negative) clamp to an empty view: a
   * negative left shift is UB in C11 and an empty rect is the honest
   * answer for a degenerate canvas anyway. Compare BEFORE subtracting —
   * canvas_h near INT32_MIN would overflow the difference first. */
  int32_t gh = canvas_h > TOD_COOP_HUD_STRIP_H
                   ? canvas_h - TOD_COOP_HUD_STRIP_H
                   : 0;

  if (canvas_w < 0)
    canvas_w = 0;
  view->x = 0;
  view->y = 0;
  view->w = (int64_t)canvas_w << TOD_COOP_FP_SHIFT;
  view->h = (int64_t)gh << TOD_COOP_FP_SHIFT;
}

void tod_coop_init(tod_coop_state *st, uint32_t joined,
                   const tod_sim_rect *view, const tod_sim_rect *map,
                   int64_t margin)
{
  int seat;
  int64_t cx, cy;

  memset(st, 0, sizeof *st);
  st->view = *view;
  st->map = *map;
  st->margin = margin;
  for (seat = 0; seat < TOD_SIM_SEATS; seat++) {
    if (joined & (1u << seat))
      st->hero[seat].flags = TOD_COOP_GUARDED;
    /* heroes start at the map centre with zero sprite extent: extents are
     * animation data, callers assign them (L2) or fix them (tests) */
    st->hero[seat].x = st->map.x + st->map.w / 2;
    st->hero[seat].y = st->map.y + st->map.h / 2;
  }

  /* §5.1: the lowest joined slot initially owns the camera; the view starts
   * centred on the owner anchor, clamped into the feasible set */
  st->cam_owner = tod_coop_lowest_eligible(st);
  cx = st->map.x + st->map.w / 2 - st->view.w / 2;
  cy = st->map.y + st->map.h / 2 - st->view.h / 2;
  st->cam_x = cx;
  st->cam_y = cy;
  tod_coop_camera_clamp(st, &cx, &cy);
  st->cam_x = cx;
  st->cam_y = cy;
}

/* Safe-rectangle insets of seat i: R_i = view inset by margin + half-extent
 * on each side (§5.2), relative to the view origin. */
static void tod_coop_safe_offsets(const tod_coop_state *st, int seat,
                                  int64_t *loff, int64_t *toff,
                                  int64_t *roff, int64_t *boff)
{
  const tod_sim_hero *h = &st->hero[seat];

  *loff = st->margin + h->hw;
  *toff = st->margin + h->hh;
  *roff = st->view.w - st->margin - h->hw;
  *boff = st->view.h - st->margin - h->hh;
}

void tod_coop_safe_rect(const tod_coop_state *st, int seat, int64_t *l,
                        int64_t *t, int64_t *r, int64_t *b)
{
  int64_t loff, toff, roff, boff;

  tod_coop_safe_offsets(st, seat, &loff, &toff, &roff, &boff);
  *l = st->cam_x + loff;
  *t = st->cam_y + toff;
  *r = st->cam_x + roff;
  *b = st->cam_y + boff;
}

/* Clamp v into [lo, hi]; a degenerate (empty) range collapses to its
 * midpoint — deterministic and as central as the view allows. */
static int64_t tod_coop_clamp_axis(int64_t v, int64_t lo, int64_t hi)
{
  if (lo > hi)
    return (lo + hi) / 2;
  if (v < lo)
    return lo;
  if (v > hi)
    return hi;
  return v;
}

void tod_coop_move_hero(tod_coop_state *st, int seat, int64_t x, int64_t y)
{
  tod_sim_hero *h;

  if (seat < 0 || seat >= TOD_SIM_SEATS)
    return;
  h = &st->hero[seat];

  /* the map binds everyone — owner, leashed humans and AI heroes alike.
   * Map rects are half-open: the last valid anchor is one fixed unit
   * below the far edge, not on it. */
  x = tod_coop_clamp_axis(x, st->map.x, st->map.x + st->map.w - 1);
  y = tod_coop_clamp_axis(y, st->map.y, st->map.y + st->map.h - 1);

  /* the invisible leash: guarded seats stay inside their safe rectangle
   * against the current camera (non-binding for a following owner) */
  if (tod_coop_guarded(st, seat)) {
    int64_t l, t, r, b;

    tod_coop_safe_rect(st, seat, &l, &t, &r, &b);
    x = tod_coop_clamp_axis(x, l, r);
    y = tod_coop_clamp_axis(y, t, b);
  }
  h->x = x;
  h->y = y;
}

/* Clamp `desired` into [lo, hi]; an empty range denies the movement and
 * holds `prev` (§5.2: the camera freezes until the party regroups). */
static int64_t tod_coop_axis_hold(int64_t desired, int64_t lo, int64_t hi,
                                  int64_t prev)
{
  if (lo > hi)
    return prev;
  if (desired < lo)
    return lo;
  if (desired > hi)
    return hi;
  return desired;
}

void tod_coop_camera_clamp(const tod_coop_state *st, int64_t *cx, int64_t *cy)
{
  int64_t lo_x, hi_x, lo_y, hi_y;
  int seat;

  /* map limits: the view rectangle stays inside the map (a map smaller
   * than the view collapses; the hold rule keeps the previous origin) */
  lo_x = st->map.x;
  hi_x = st->map.x + st->map.w - st->view.w;
  lo_y = st->map.y;
  hi_y = st->map.y + st->map.h - st->view.h;

  /* feasible camera origin: every guarded hero keeps its anchor inside
   * R_i => cam ∈ [x_i - r_off, x_i - l_off] per axis (§5.2); the owner
   * cannot drag the camera away and strand the others */
  for (seat = 0; seat < TOD_SIM_SEATS; seat++) {
    int64_t loff, toff, roff, boff;

    if (!tod_coop_guarded(st, seat))
      continue;
    tod_coop_safe_offsets(st, seat, &loff, &toff, &roff, &boff);
    if (st->hero[seat].x - roff > lo_x)
      lo_x = st->hero[seat].x - roff;
    if (st->hero[seat].x - loff < hi_x)
      hi_x = st->hero[seat].x - loff;
    if (st->hero[seat].y - boff > lo_y)
      lo_y = st->hero[seat].y - boff;
    if (st->hero[seat].y - toff < hi_y)
      hi_y = st->hero[seat].y - toff;
  }

  *cx = tod_coop_axis_hold(*cx, lo_x, hi_x, st->cam_x);
  *cy = tod_coop_axis_hold(*cy, lo_y, hi_y, st->cam_y);
}

void tod_coop_camera_command(tod_coop_state *st, uint32_t request,
                             uint32_t accept)
{
  int seat, live = 0;

  for (seat = 0; seat < TOD_SIM_SEATS; seat++)
    if (tod_coop_guarded(st, seat))
      live |= 1u << seat;

  /* requests latch (a later accept may grant them) while the requester
   * could still receive the camera; departed seats drop out */
  st->cam_requests = (st->cam_requests | request) & (uint32_t)live;

  /* rule 1 (§5.1): an unowned camera, or an owner who left / lost the
   * eligible deployed hero, falls to the lowest connected eligible seat;
   * with none the camera is unowned and the view stays put */
  if (st->cam_owner < 0 || !tod_coop_guarded(st, st->cam_owner))
    st->cam_owner = tod_coop_lowest_eligible(st);

  /* rule 2 (§5.1): with the owner's accept, transfer to the lowest
   * requesting eligible seat — ascending slot ID breaks simultaneity.
   * Only the owner's accept bit can grant; no owner, no transfer. */
  if (st->cam_owner >= 0 && (accept & (1u << st->cam_owner)) &&
      (st->cam_requests & ~(1u << st->cam_owner))) {
    uint32_t want = st->cam_requests & ~(1u << st->cam_owner);

    for (seat = 0; seat < TOD_SIM_SEATS; seat++) {
      if ((want & (1u << seat)) && tod_coop_guarded(st, seat)) {
        st->cam_owner = seat;
        st->cam_requests &= ~(1u << seat);
        break;
      }
    }
  }
}

void tod_coop_tick(tod_coop_state *st, const tod_sim_input *in)
{
  int seat;

  /* 1. ownership commands — atomic at this tick boundary (§5.1) */
  tod_coop_camera_command(st, in->cam_request, in->cam_accept);

  /* 2. camera step: follow the owner anchor, feasibility-clamped; an
   * unowned camera preserves a stable view while revival/defeat resolve */
  if (st->cam_owner >= 0) {
    int64_t cx = st->hero[st->cam_owner].x - st->view.w / 2;
    int64_t cy = st->hero[st->cam_owner].y - st->view.h / 2;

    tod_coop_camera_clamp(st, &cx, &cy);
    st->cam_x = cx;
    st->cam_y = cy;
  }

  /* 3. leash + post-step validation: every guarded seat inside R_i against
   * the FINAL camera of this tick — no presented frame shows a living
   * active human outside its safe rectangle (§5.2) */
  for (seat = 0; seat < TOD_SIM_SEATS; seat++) {
    if (tod_coop_guarded(st, seat))
      tod_coop_move_hero(st, seat, st->hero[seat].x, st->hero[seat].y);
  }
}

void tod_coop_hud_layout(tod_coop_hud *out, const tod_coop_state *st,
                         int32_t canvas_w, int32_t canvas_h)
{
  /* degenerate canvases clamp to empty drawing geometry, mirroring
   * tod_coop_view_for_canvas (compare before subtracting: an INT32_MIN
   * canvas must overflow nothing) */
  int32_t gh = canvas_h > TOD_COOP_HUD_STRIP_H
                   ? canvas_h - TOD_COOP_HUD_STRIP_H
                   : 0;
  int32_t cw = canvas_w > 0 ? canvas_w : 0;
  int32_t pw = cw / TOD_SIM_SEATS;
  /* the strip never extends past the canvas itself: at degenerate canvas
   * heights the panels shrink to the space that is actually there */
  int32_t sh = canvas_h > gh ? canvas_h - gh : 0;
  int seat;

  out->gameplay_x = 0;
  out->gameplay_y = 0;
  out->gameplay_w = cw;
  out->gameplay_h = gh;
  for (seat = 0; seat < TOD_SIM_SEATS; seat++) {
    out->seat[seat].x = seat * pw;
    out->seat[seat].y = gh;
    out->seat[seat].w = seat == TOD_SIM_SEATS - 1 ? cw - seat * pw : pw;
    out->seat[seat].h = sh;
    out->seat[seat].owner_marker = st->cam_owner == seat;
  }
}
