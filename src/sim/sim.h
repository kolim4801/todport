/* SPDX-License-Identifier: GPL-3.0-or-later */
/* sim: world, actors, combat, items, quests, session ownership, saves (ARCHITECTURE.md).
 * L0-5: deterministic session core — seeded world RNG (explicit streams,
 * D-005), canonical per-tick input record, FNV-1a/64 replay digest and the
 * synthetic input script behind `--replay N`. The world evolution itself is
 * a placeholder fixed-point model until the L2 world slices land; the
 * determinism contract (same seed + same inputs => same digest on every
 * architecture) is the shipped feature of this slice.
 * L0-6: coop groundwork — shared-screen camera model, screen-boundary-guard
 * leash and HUD geometry (MASTER-PLAN §5.1–5.3, D-003d) as a pure integer
 * layer: no SDL, no assets, deterministic fixed order every tick. */
#ifndef TOD_SIM_H
#define TOD_SIM_H

#include <stdint.h>

#include "core/core.h"

/* Component id as listed in ARCHITECTURE.md / tod_components(). */
const char *tod_sim_component(void);

/* Couch-coop seat count ceiling (D-003d: up to 4 humans, shared screen). */
#define TOD_SIM_SEATS 4

/* Command bits per seat — the canonical sim encoding of the L0-4 input
 * layer's commands. Input constructs them, sim never interprets devices
 * (ARCHITECTURE.md: sim may not depend on device events). */
#define TOD_SIM_CMD_RIGHT    (1u << 0)
#define TOD_SIM_CMD_LEFT     (1u << 1)
#define TOD_SIM_CMD_DOWN     (1u << 2)
#define TOD_SIM_CMD_UP       (1u << 3)
#define TOD_SIM_CMD_ATTACK   (1u << 4)
#define TOD_SIM_CMD_INTERACT (1u << 5)

/* Canonical per-tick input: every device gesture of a tick has already been
 * reduced to these words — the replay record never contains raw events,
 * timings or pointer trails (fixed-tick quantisation, D-005). */
typedef struct {
  uint32_t buttons[TOD_SIM_SEATS]; /* OR of held commands, seat-indexed */
  int32_t aim_x, aim_y;            /* pointer/aim vector, sim units */
  /* L0-6 camera words (§5.1): a seat requests the camera, the owning seat
   * accepts — transfers are atomic tick commands, never mid-frame effects.
   * tod_sim_tick does not read them; the coop layer does. The script
   * stream leaves both zero: replay runs never gesture for the camera. */
  uint32_t cam_request;            /* bit per seat: seat asks for the camera */
  uint32_t cam_accept;             /* bit per seat: owning seat grants */
} tod_sim_input;

/* Deterministic session state. Everything that influences the future is a
 * member — no hidden globals, no wall clock, no allocation. */
typedef struct {
  uint64_t tick;     /* executed fixed ticks */
  tod_rng rng;       /* world stream: combat rolls, spawns (D-005) */
  int64_t px, py;    /* party anchor, 16.16 fixed point (placeholder) */
  uint32_t hp;       /* hero HP pool (placeholder) */
  uint32_t spawns;   /* spawned-actor counter (placeholder) */
  uint64_t events;   /* occurred-event bitmask (placeholder) */
} tod_sim_state;

/* Reset to tick 0 with the world RNG stream seeded from `seed`. */
void tod_sim_init(tod_sim_state *st, uint64_t seed);

/* Advance exactly one fixed tick under the canonical input word. Pure
 * integer arithmetic + tod_rng draws only — the digest-visible state is a
 * deterministic function of (seed, tick, inputs). */
void tod_sim_tick(tod_sim_state *st, const tod_sim_input *in);

/* Fold the canonical state encoding into a caller hasher (domain-tagged,
 * little-endian fixed field order; rng state included so stream position
 * is digest-visible). */
void tod_sim_hash(const tod_sim_state *st, tod_hasher *h);

/* Convenience: FNV-1a/64 digest of the full state — the replay gate value. */
uint64_t tod_sim_digest(const tod_sim_state *st);

/* --- Synthetic input script (headless replay gate) ---------------------- */
/* Deterministic per-tick input generator for `--replay N` and the tests:
 * a separate tod_rng stream (domain-separated seed), so "same inputs" is a
 * reproducible property of (seed, tick) instead of recorded hardware
 * events. Real gameplay feeds tod_sim_input from the input layer; the
 * script never runs outside headless gates. */
typedef struct {
  tod_rng rng; /* script stream — distinct from the world stream */
} tod_sim_script;

/* Script stream seed: "tod-scri" ASCII domain separator — must differ from
 * every other stream derivation to keep worlds and scripts independent. */
#define TOD_SIM_SCRIPT_SEED_XOR 0x746f642d73637269ull

void tod_sim_script_init(tod_sim_script *sc, uint64_t seed);

/* Produce the input word for the next tick (advances the script stream). */
void tod_sim_script_next(tod_sim_script *sc, tod_sim_input *out);

/* --- Coop groundwork: camera model + screen-boundary guard (L0-6) -------- */
/* Implements MASTER-PLAN §5.1–5.3 within D-003d as a pure sim layer: one
 * session, one world, one shared viewport, up to four human seats on one
 * screen — never a split screen, never a net session. All geometry is
 * int64 16.16 fixed point (matching px/py), all resolution order is fixed
 * and documented, so identical sessions evolve identically on every
 * architecture. Asset-free by design: sprite extents, margins and HUD strip
 * are explicit parameters; the L2 world supplies real values, the L0 tests
 * fixed ones.
 *
 * L0 hero model: seat i owns hero i 1:1 (the §5.1 claim arbitration over a
 * free hero pool needs the L2 hero roster; with a fixed 1:1 mapping
 * duplicate claims are structurally impossible). Camera ownership is
 * separate state and never transfers hero ownership. */

/* Axis-aligned rectangle, 16.16 fixed point, half-open [x, x+w) × [y, y+h).
 * The view rectangle is the LOGICAL visible gameplay area — permanent HUD
 * and letterboxing already excluded, never physical window pixels (§5.2). */
typedef struct {
  int64_t x, y, w, h;
} tod_sim_rect;

/* Per-seat flags. A "guarded" seat (connected human with a deployed hero)
 * is subject to the boundary guard and camera-eligibility rules; reserve
 * and AI heroes only ever see the map clamp until the L2 world lands. */
#define TOD_COOP_FLAG_CONNECTED (1u << 0) /* seat occupied this session */
#define TOD_COOP_FLAG_HUMAN     (1u << 1) /* hero steered by a human */
#define TOD_COOP_FLAG_DEPLOYED  (1u << 2) /* eligible deployed hero */
#define TOD_COOP_GUARDED \
  (TOD_COOP_FLAG_CONNECTED | TOD_COOP_FLAG_HUMAN | TOD_COOP_FLAG_DEPLOYED)

/* Ground anchor of one hero as seen by the guard layer. hw/hh is the
 * maximum visible sprite half-extent (incl. current animation height);
 * callers assign it from animation data — L0 tests use fixed values. */
typedef struct {
  int64_t x, y;           /* ground anchor, 16.16 */
  int64_t hw, hh;         /* max visible half-extent, 16.16 */
  uint32_t flags;         /* TOD_COOP_FLAG_* */
} tod_sim_hero;

/* Coop session state. tod_coop_* is deterministic pure state: no wall
 * clock, no allocation, no device events — the fixed documented tick order
 * is ownership commands -> camera step -> leash/validation (§5.2). */
typedef struct {
  tod_sim_hero hero[TOD_SIM_SEATS]; /* seat-indexed anchors (L0: 1:1) */
  int cam_owner;                    /* owning seat, -1 = stable view (§5.1) */
  int64_t cam_x, cam_y;             /* camera translation c: view origin in
                                       ground coords, 16.16 */
  tod_sim_rect view;   /* logical visible gameplay rect, frozen for a replay
                        * — visual resizes never move it mid-run (§5.2) */
  tod_sim_rect map;    /* map limits, ground coords */
  int64_t margin;      /* safety margin inside the view, 16.16 */
  uint32_t cam_requests; /* pending camera-request bits (request/accept may
                          * arrive in different ticks, §5.1) */
} tod_coop_state;

/* View rect for a canvas in logical pixels (identity projection: one world
 * unit == one logical pixel — the P hook stays a seam for the L2 render
 * projection). Excludes the permanent HUD strip: w × (h - strip). */
void tod_coop_view_for_canvas(tod_sim_rect *view, int32_t canvas_w,
                              int32_t canvas_h);

/* Session init: `joined` is the human seat mask; every joined seat starts
 * CONNECTED|HUMAN|DEPLOYED with zero sprite extent at the map centre. The
 * lowest joined slot initially owns the camera (§5.1); the camera starts
 * centred on it and inside the feasible set. */
void tod_coop_init(tod_coop_state *st, uint32_t joined,
                   const tod_sim_rect *view, const tod_sim_rect *map,
                   int64_t margin);

/* Safe rectangle R_i of seat i in ground coords: the view inset by the
 * margin and the hero half-extents (§5.2), written through l/t/r/b. */
void tod_coop_safe_rect(const tod_coop_state *st, int seat, int64_t *l,
                        int64_t *t, int64_t *r, int64_t *b);

/* Boundary-guard movement (§5.2): clamp a proposal for seat i. Everyone is
 * bound by the map; every guarded seat is additionally clamped into R_i
 * against the CURRENT camera — the invisible leash for non-owners, and for
 * the owner exactly when the camera cannot follow (pinned at a limit).
 * Degenerate R_i (view smaller than margin+extent) collapses to its
 * midpoint: deterministic, never outside the view. The retain-previous
 * branch of the sweep (no feasible advance) first bites once the L2 world
 * adds collision — the accepted position is always inside R_i here. */
void tod_coop_move_hero(tod_coop_state *st, int seat, int64_t x, int64_t y);

/* Camera feasibility clamp (§5.2): clamp a desired view origin into the
 * intersection over guarded seats of [x_i - r_off, x_i - l_off] per axis
 * (likewise y) and the map limits — an owner cannot drag the camera away
 * and strand others. An empty intersection denies movement on that axis:
 * the previous camera value holds until the party regroups. */
void tod_coop_camera_clamp(const tod_coop_state *st, int64_t *cx, int64_t *cy);

/* Camera ownership commands (§5.1), atomic at the tick boundary and in a
 * fixed order: (1) an unowned camera, or an owner who left / lost the
 * eligible deployed hero, goes to the lowest connected eligible seat, else
 * -1 (stable view: the translation is preserved while revival/defeat
 * resolve); (2) with the owner's accept bit and pending requests, the
 * camera transfers to the lowest requesting eligible seat — simultaneous
 * accepted requests resolve by ascending slot ID. Transfers never touch
 * the hero table (camera ownership is separate from hero ownership). */
void tod_coop_camera_command(tod_coop_state *st, uint32_t request,
                             uint32_t accept);

/* One coop tick in the fixed order of §5.2: ownership commands, camera
 * step (follow the owner anchor, feasibility-clamped; unowned = stable
 * view), then leash every guarded seat against the final camera — the
 * post-step validation leaves no living active human outside R_i in a
 * presented frame. Hero movement proposals reach the layer through
 * tod_coop_move_hero between ticks (L2: per hero per world tick). */
void tod_coop_tick(tod_coop_state *st, const tod_sim_input *in);

/* --- HUD placement (§5.1, L0 placeholder chrome) -------------------------- */
/* Logical-pixel (integer) drawing layout only: a permanent bottom strip of
 * TOD_COOP_HUD_STRIP_H logical px with four equal status panels in ascending
 * seat order (the last panel absorbs the division remainder — no float, no
 * layout RNG), each labelled panel showing the camera-owner marker on the
 * owning seat. The strip height mirrors the original party-bar placement
 * until asset RE fixes real metrics; letterboxing is zero until video RE.
 * Drawing geometry only: the guard reads st->view, so a live canvas resize
 * can never move the logical sim bounds of a running replay (§5.2). */
#define TOD_COOP_HUD_STRIP_H 80

typedef struct {
  int32_t x, y, w, h; /* status panel rect, logical px */
  int owner_marker;   /* 1 if this seat owns the camera */
} tod_coop_hud_seat;

typedef struct {
  int32_t gameplay_x, gameplay_y, gameplay_w, gameplay_h; /* visible rect */
  tod_coop_hud_seat seat[TOD_SIM_SEATS];
} tod_coop_hud;

void tod_coop_hud_layout(tod_coop_hud *out, const tod_coop_state *st,
                         int32_t canvas_w, int32_t canvas_h);

#endif
