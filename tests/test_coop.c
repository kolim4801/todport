/* SPDX-License-Identifier: GPL-3.0-or-later */
/* test_coop -- L0-6 gate: shared-screen camera model + screen-boundary
 * guard as pure integer sim state (MASTER-PLAN §5.1–5.3, D-003d). Covers
 * leash mathematics (safe-rect clamping per edge + axis independence,
 * degenerate-view midpoint collapse, map-only clamp for unguarded seats),
 * the camera feasibility clamp (an owner cannot strand others, empty
 * intersection freezes the axis), camera-owner rules (lowest-joined init,
 * accept transfer, ascending slot on simultaneous requests, latched
 * requests, disconnect/death fallback to lowest eligible, -1 stable view,
 * revival re-acquisition, transfers never touch the hero table), handoff
 * at split (camera stays valid, panning only inside the feasible set while
 * the party regroups), HUD placement (ascending panels, owner marker,
 * gameplay rect excludes the strip, guard independent of drawing canvas)
 * and whole-state determinism of the scripted tick pipeline. */
#include <stdio.h>
#include <string.h>

#include "sim/sim.h"

#define CHECK(cond) do { \
    if (!(cond)) { \
      fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
      return 1; \
    } \
  } while (0)

/* logical pixel -> 16.16 fixed (multiply: shifting negatives is UB in C11) */
#define PX(v) ((int64_t)(v) * 65536)

/* Standard fixture: 640x480 canvas (=> 640x400 view), 4096x4096 map,
 * 8 px margin, 16 px hero half-extents => safe insets 24 / 616 / 24 / 376. */
static void fixture(tod_coop_state *st, uint32_t joined)
{
  tod_sim_rect view, map;

  tod_coop_view_for_canvas(&view, 640, 480);
  map.x = 0;
  map.y = 0;
  map.w = PX(4096);
  map.h = PX(4096);
  tod_coop_init(st, joined, &view, &map, PX(8));
  st->hero[0].hw = st->hero[0].hh = PX(16);
  st->hero[1].hw = st->hero[1].hh = PX(16);
  st->hero[2].hw = st->hero[2].hh = PX(16);
  st->hero[3].hw = st->hero[3].hh = PX(16);
}

static void tick_cmd(tod_coop_state *st, uint32_t request, uint32_t accept)
{
  tod_sim_input in;

  memset(&in, 0, sizeof in);
  in.cam_request = request;
  in.cam_accept = accept;
  tod_coop_tick(st, &in);
}

int main(void)
{
  /* --- init: lowest joined slot owns the camera (§5.1) ----------------- */
  {
    tod_coop_state st;

    fixture(&st, 0xb); /* seats 0, 1, 3 joined */
    CHECK(st.cam_owner == 0);
    CHECK((st.hero[1].flags & TOD_COOP_GUARDED) == TOD_COOP_GUARDED);
    CHECK(st.hero[2].flags == 0); /* seat 2 not joined */
    /* heroes at the map centre; camera centred on the owner anchor */
    CHECK(st.hero[0].x == PX(2048) && st.hero[3].y == PX(2048));
    CHECK(st.cam_x == PX(1728) && st.cam_y == PX(1848));
  }

  /* --- view helper: HUD strip excluded, logical units ------------------- */
  {
    tod_sim_rect view;

    tod_coop_view_for_canvas(&view, 640, 480);
    CHECK(view.x == 0 && view.y == 0);
    CHECK(view.w == PX(640) && view.h == PX(400));
    /* degenerate canvases clamp to an empty view, never a negative shift */
    tod_coop_view_for_canvas(&view, 640, 60);
    CHECK(view.w == PX(640) && view.h == 0);
    tod_coop_view_for_canvas(&view, -4, 0);
    CHECK(view.w == 0 && view.h == 0);
  }

  /* --- leash mathematics: per-edge clamp into R_i (§5.2) ---------------- */
  {
    tod_coop_state st;
    int64_t l, t, r, b;

    fixture(&st, 0x3);
    tod_coop_safe_rect(&st, 1, &l, &t, &r, &b);
    CHECK(l == PX(1752) && t == PX(1872)); /* cam(1728,1848) + 24 */
    CHECK(r == PX(2344) && b == PX(2224)); /* cam + 616 / + 376 */

    tod_coop_move_hero(&st, 1, PX(4000), PX(2048)); /* right */
    CHECK(st.hero[1].x == PX(2344) && st.hero[1].y == PX(2048));
    tod_coop_move_hero(&st, 1, PX(0), PX(2048)); /* left */
    CHECK(st.hero[1].x == PX(1752));
    tod_coop_move_hero(&st, 1, PX(2048), PX(0)); /* up */
    CHECK(st.hero[1].y == PX(1872));
    tod_coop_move_hero(&st, 1, PX(2048), PX(4000)); /* down */
    CHECK(st.hero[1].y == PX(2224));
    tod_coop_move_hero(&st, 1, PX(4000), PX(4000)); /* diagonal: per axis */
    CHECK(st.hero[1].x == PX(2344) && st.hero[1].y == PX(2224));
    tod_coop_move_hero(&st, 1, PX(2000), PX(2000)); /* interior: untouched */
    CHECK(st.hero[1].x == PX(2000) && st.hero[1].y == PX(2000));
  }

  /* --- unguarded seats: map clamp only, no view leash ------------------- */
  {
    tod_coop_state st;

    fixture(&st, 0x1); /* seat 1 not joined => unguarded */
    tod_coop_move_hero(&st, 1, PX(4000), PX(100));
    CHECK(st.hero[1].x == PX(4000) && st.hero[1].y == PX(100));
    tod_coop_move_hero(&st, 1, PX(5000), PX(-50)); /* beyond the map */
    CHECK(st.hero[1].x == PX(4096) - 1); /* half-open: last unit inside */
    CHECK(st.hero[1].y == PX(0));
  }

  /* --- degenerate safe rect collapses to the midpoint ------------------- */
  {
    tod_coop_state st;
    tod_sim_rect view, map;

    /* width 60 < 2*(margin 8 + extent 32): R_x = [cam+40, cam+20] empty */
    view.x = 0;
    view.y = 0;
    view.w = PX(60);
    view.h = PX(400);
    map.x = map.y = 0;
    map.w = map.h = PX(4096);
    tod_coop_init(&st, 0x1, &view, &map, PX(8));
    CHECK(st.cam_x == PX(2018)); /* centred on the owner, feasible */
    st.hero[0].hw = st.hero[0].hh = PX(32);
    tod_coop_move_hero(&st, 0, PX(2100), PX(2048));
    CHECK(st.hero[0].x == PX(2048)); /* midpoint of [2058, 2038], not an edge */
  }

  /* --- camera clamp: the owner cannot strand others (§5.2) -------------- */
  {
    tod_coop_state st;

    fixture(&st, 0x3);
    st.hero[0].x = PX(2600); /* owner walks right */
    tick_cmd(&st, 0, 0);
    /* desired 2280 clamps to 2024: seat 1's leash end bounds the camera */
    CHECK(st.cam_x == PX(2024));
    CHECK(st.hero[0].x == PX(2600)); /* still inside R_0 = [2048,2640] */

    st.hero[0].x = PX(3200); /* owner bolts far beyond feasibility */
    tick_cmd(&st, 0, 0);
    /* intersection [1984+? ,2024] empty => movement denied, axis held */
    CHECK(st.cam_x == PX(2024));
    CHECK(st.hero[0].x == PX(2640)); /* post-step leash: back to R_0 edge */
    CHECK(st.hero[1].x == PX(2048));
  }

  /* --- camera-owner rules (§5.1) ---------------------------------------- */
  {
    tod_coop_state st, snap;

    fixture(&st, 0xf);
    CHECK(st.cam_owner == 0);

    /* accept from a NON-owner grants nothing */
    tick_cmd(&st, 1u << 2, 1u << 1);
    CHECK(st.cam_owner == 0);

    /* request + owner accept => transfer; hero table untouched */
    memcpy(&snap, &st, sizeof st);
    tick_cmd(&st, 1u << 2, 1u << 0);
    CHECK(st.cam_owner == 2);
    CHECK(memcmp(st.hero, snap.hero, sizeof st.hero) == 0);

    /* simultaneous requests resolve by ascending slot ID */
    fixture(&st, 0xf);
    tick_cmd(&st, (1u << 3) | (1u << 1), 1u << 0);
    CHECK(st.cam_owner == 1);

    /* requests latch: a later accept grants the pending request */
    fixture(&st, 0xf);
    tick_cmd(&st, 1u << 2, 0);
    CHECK(st.cam_owner == 0);
    tick_cmd(&st, 0, 1u << 0);
    CHECK(st.cam_owner == 2);

    /* owner disconnect: lowest connected eligible seat takes the camera */
    fixture(&st, 0x3);
    st.hero[0].flags &= ~(uint32_t)TOD_COOP_FLAG_CONNECTED;
    tick_cmd(&st, 0, 0);
    CHECK(st.cam_owner == 1);

    /* no eligible seat at all: unowned, stable view preserved (§5.1) */
    fixture(&st, 0x1);
    st.hero[0].flags &= ~(uint32_t)TOD_COOP_FLAG_DEPLOYED; /* owner died */
    {
      int64_t cx = st.cam_x, cy = st.cam_y;

      tick_cmd(&st, 0, 0);
      CHECK(st.cam_owner == -1);
      CHECK(st.cam_x == cx && st.cam_y == cy);
      /* unowned camera never follows; the view stays put */
      st.hero[0].x = PX(3000);
      tick_cmd(&st, 0, 0);
      CHECK(st.cam_x == cx && st.cam_y == cy);

      /* revival re-acquires the lowest eligible seat */
      st.hero[0].flags |= TOD_COOP_FLAG_DEPLOYED;
      tick_cmd(&st, 0, 0);
      CHECK(st.cam_owner == 0);
    }
  }

  /* --- handoff at split (§5.3): bounds never relax ---------------------- */
  {
    tod_coop_state st;

    fixture(&st, 0x3);
    st.hero[0].x = PX(2600); /* owner walks right, camera tracks to 2024 */
    tick_cmd(&st, 0, 0);
    CHECK(st.cam_x == PX(2024) && st.hero[0].x == PX(2600));
    st.hero[0].x = PX(3200); /* bolts: axis held, hero leashed at 2640 */
    tick_cmd(&st, 0, 0);
    CHECK(st.cam_x == PX(2024) && st.hero[0].x == PX(2640));

    /* seat 1 requests, owner accepts: handoff keeps the camera valid */
    tick_cmd(&st, 1u << 1, 1u << 0);
    CHECK(st.cam_owner == 1);
    CHECK(st.cam_x == PX(2024)); /* single-point intersection: no jump */
    CHECK(st.hero[0].x == PX(2640) && st.hero[1].x == PX(2048));

    /* the new owner cannot relax bounds either: panning stays feasible */
    tod_coop_move_hero(&st, 1, PX(1200), PX(2048));
    CHECK(st.hero[1].x == PX(2048)); /* owner leashed: camera pinned */
    tick_cmd(&st, 0, 0);
    CHECK(st.cam_x == PX(2024));

    /* regroup: seat 0 walks left, the intersection reopens, camera pans */
    tod_coop_move_hero(&st, 0, PX(1500), PX(2048));
    CHECK(st.hero[0].x == PX(2048));
    tick_cmd(&st, 0, 0);
    CHECK(st.cam_x == PX(1728)); /* follow seat 1 again, inside the set */
    CHECK(st.hero[0].x >= PX(1752) && st.hero[0].x <= PX(2344));
    CHECK(st.hero[1].x >= PX(1752) && st.hero[1].x <= PX(2344));
  }

  /* --- HUD placement (§5.1) --------------------------------------------- */
  {
    tod_coop_state st;
    tod_coop_hud hud;
    int seat;

    fixture(&st, 0xf);
    tod_coop_hud_layout(&hud, &st, 640, 480);
    CHECK(hud.gameplay_x == 0 && hud.gameplay_y == 0);
    CHECK(hud.gameplay_w == 640 && hud.gameplay_h == 400);
    for (seat = 0; seat < TOD_SIM_SEATS; seat++) {
      CHECK(hud.seat[seat].x == seat * 160);
      CHECK(hud.seat[seat].y == 400);
      CHECK(hud.seat[seat].w == 160 && hud.seat[seat].h == 80);
      CHECK(hud.seat[seat].owner_marker == (seat == 0));
    }

    /* odd canvas: last panel absorbs the remainder, ascending order */
    tod_coop_hud_layout(&hud, &st, 642, 480);
    CHECK(hud.seat[3].x == 480 && hud.seat[3].w == 162);
    CHECK(hud.gameplay_h == 400);

    /* degenerate canvases: drawing geometry stays inside the canvas */
    tod_coop_hud_layout(&hud, &st, 640, 60);
    CHECK(hud.gameplay_h == 0 && hud.seat[0].y == 0 && hud.seat[3].y == 0);
    CHECK(hud.seat[0].h == 60 && hud.seat[3].h == 60); /* shrunk strip */
    tod_coop_hud_layout(&hud, &st, -4, 0);
    CHECK(hud.gameplay_w == 0 && hud.seat[3].w == 0);
    CHECK(hud.seat[3].h == 0);

    /* marker follows the handoff */
    tick_cmd(&st, 1u << 3, 1u << 0);
    tod_coop_hud_layout(&hud, &st, 640, 480);
    CHECK(hud.seat[3].owner_marker == 1 && hud.seat[0].owner_marker == 0);

    /* drawing geometry never moves the logical sim bounds (§5.2): the
     * guard reads st->view, not the canvas the presenter happens to use */
    {
      int64_t x = PX(4000), y = PX(2048);

      tod_coop_hud_layout(&hud, &st, 1920, 1080); /* visual resize */
      CHECK(hud.gameplay_w == 1920 && hud.gameplay_h == 1000);
      tod_coop_move_hero(&st, 1, x, y);
      CHECK(st.hero[1].x == PX(2344)); /* same leash as the 640x400 view */
    }
  }

  /* --- determinism: identical sessions evolve identically --------------- */
  {
    tod_coop_state a, b;
    tod_sim_input in;
    int i;

    fixture(&a, 0xf);
    fixture(&b, 0xf);
    for (i = 0; i < 32; i++) {
      memset(&in, 0, sizeof in);
      in.cam_request = (uint32_t)(1u << (i % 4));
      in.cam_accept = (i % 5 == 0) ? 1u : 0u;
      tod_coop_tick(&a, &in);
      tod_coop_tick(&b, &in);
      tod_coop_move_hero(&a, i & 1, PX(3000 + i), PX(2048 + 7 * i));
      tod_coop_move_hero(&b, i & 1, PX(3000 + i), PX(2048 + 7 * i));
      tod_coop_move_hero(&a, 2, PX(4000 - 3 * i), PX(100));
      tod_coop_move_hero(&b, 2, PX(4000 - 3 * i), PX(100));
    }
    CHECK(memcmp(&a, &b, sizeof a) == 0);

    /* divergence sanity: the owner granting a latched request transfers in
     * `a` only — the states must part ways */
    CHECK((a.cam_requests & ~(1u << a.cam_owner)) != 0); /* someone waits */
    memset(&in, 0, sizeof in);
    in.cam_accept = 1u << a.cam_owner;
    tod_coop_tick(&a, &in);
    CHECK(a.cam_owner != b.cam_owner);
    CHECK(memcmp(&a, &b, sizeof a) != 0);
  }

  printf("coop: all gates passed\n");
  return 0;
}
