/* SPDX-License-Identifier: GPL-3.0-or-later */
/* test_input -- L0-4 input gate: mouse+KB reference commands (seat 0),
 * menu/gameplay context columns, the D-003a touch boundary (gameplay touch
 * rejected + counted, menu touch = pointer + tap-confirm), pad hotplug with
 * seat adoption/ownership/explicit reassignment, deadzone math, INI-driven
 * binding overrides and event-stream determinism (D-005 groundwork). All
 * driven through neutral tod_events — no SDL here. */
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "input/input.h"
#include "platform/platform.h"

#define CHECK(cond) do { \
    if (!(cond)) { \
      fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
      return 1; \
    } \
  } while (0)

#define FEQ(a, b) (fabsf((a) - (b)) < 1e-4f)
#define ABIT(a) (1u << (a))
/* C11 forbids &f(args); stage the event in a local for the feed */
#define FEED(inp, callexpr) do { \
    tod_event _ev = (callexpr); \
    tod_input_handle_event((inp), &_ev); \
  } while (0)

static tod_event ev_key(tod_key k, int down)
{
  tod_event ev;
  memset(&ev, 0, sizeof ev);
  ev.type = TOD_EV_KEY;
  ev.down = (uint8_t)(down != 0);
  ev.code = (int16_t)k;
  return ev;
}

static tod_event ev_mouse_btn(int btn, int down, int x, int y)
{
  tod_event ev;
  memset(&ev, 0, sizeof ev);
  ev.type = TOD_EV_MOUSE_BUTTON;
  ev.down = (uint8_t)(down != 0);
  ev.code = (int16_t)btn;
  ev.x = x;
  ev.y = y;
  return ev;
}

static tod_event ev_mouse_motion(int x, int y)
{
  tod_event ev;
  memset(&ev, 0, sizeof ev);
  ev.type = TOD_EV_MOUSE_MOTION;
  ev.x = x;
  ev.y = y;
  return ev;
}

static tod_event ev_touch(int down, float fx, float fy)
{
  tod_event ev;
  memset(&ev, 0, sizeof ev);
  ev.type = TOD_EV_TOUCH;
  ev.down = (uint8_t)(down != 0);
  ev.fx = fx;
  ev.fy = fy;
  return ev;
}

static tod_event ev_pad_added(uint32_t id, const char *name)
{
  tod_event ev;
  memset(&ev, 0, sizeof ev);
  ev.type = TOD_EV_PAD_ADDED;
  ev.device = id;
  snprintf(ev.name, sizeof ev.name, "%s", name);
  return ev;
}

static tod_event ev_pad_removed(uint32_t id)
{
  tod_event ev;
  memset(&ev, 0, sizeof ev);
  ev.type = TOD_EV_PAD_REMOVED;
  ev.device = id;
  return ev;
}

static tod_event ev_pad_btn(uint32_t id, int btn, int down)
{
  tod_event ev;
  memset(&ev, 0, sizeof ev);
  ev.type = TOD_EV_PAD_BUTTON;
  ev.device = id;
  ev.code = (int16_t)btn;
  ev.down = (uint8_t)(down != 0);
  return ev;
}

static tod_event ev_pad_axis(uint32_t id, int axis, int32_t value)
{
  tod_event ev;
  memset(&ev, 0, sizeof ev);
  ev.type = TOD_EV_PAD_AXIS;
  ev.device = id;
  ev.code = (int16_t)axis;
  ev.value = value;
  return ev;
}

static int test_names(void)
{
  CHECK(tod_action_from_name("menu_confirm") == TOD_ACT_MENU_CONFIRM);
  CHECK(tod_action_from_name("secondary") == TOD_ACT_GAME_SECONDARY);
  CHECK(tod_action_from_name("none") == TOD_ACT_NONE);
  CHECK(tod_action_from_name("bogus") == TOD_ACT_NONE);
  CHECK(strcmp(tod_action_name(TOD_ACT_PAUSE), "pause") == 0);
  CHECK(tod_key_from_name("lshift") == TOD_KEY_LSHIFT);
  CHECK(strcmp(tod_key_name(TOD_KEY_ESCAPE), "escape") == 0);
  CHECK(tod_key_from_name("nope") == TOD_KEY_UNKNOWN);
  CHECK(tod_pad_button_from_name("dpright") == 14);
  CHECK(strcmp(tod_pad_button_name(0), "south") == 0);
  CHECK(tod_pad_button_from_name("nope") == -1);
  return 0;
}

/* mouse+KB reference path: keyboard commands + mouse pointer always own
 * seat 0 (D-003c) */
static int test_mkb_reference(void)
{
  tod_input in;
  const tod_cmd *c;

  tod_input_init(&in);
  tod_input_set_viewport(&in, 640, 480);
  CHECK(in.context == TOD_CTX_GAMEPLAY);
  c = tod_input_cmd(&in, 0);
  CHECK(c != NULL && c == &in.mkb);
  CHECK(tod_input_cmd(&in, 1) == NULL); /* no pad adopted yet */

  /* held WASD -> normalised 8-direction vector in the seat-0 command */
  FEED(&in, ev_key(TOD_KEY_W, 1));
  CHECK(c->buttons == ABIT(TOD_ACT_GAME_MOVE));
  CHECK(c->pressed == ABIT(TOD_ACT_GAME_MOVE));
  CHECK(FEQ(c->move_x, 0.0f) && FEQ(c->move_y, -1.0f));
  FEED(&in, ev_key(TOD_KEY_D, 1));
  CHECK(FEQ(c->move_x, 0.70711f) && FEQ(c->move_y, -0.70711f));
  FEED(&in, ev_key(TOD_KEY_W, 0));
  CHECK(FEQ(c->move_x, 1.0f) && FEQ(c->move_y, 0.0f));
  FEED(&in, ev_key(TOD_KEY_D, 0));
  CHECK(c->buttons == 0);
  tod_input_new_frame(&in); /* drop the movement edges before the next block */

  /* return = primary held+edge, escape = pause edge (gameplay columns) */
  FEED(&in, ev_key(TOD_KEY_RETURN, 1));
  CHECK(c->buttons == ABIT(TOD_ACT_GAME_PRIMARY));
  CHECK(c->pressed == ABIT(TOD_ACT_GAME_PRIMARY));
  FEED(&in, ev_key(TOD_KEY_RETURN, 0));
  CHECK(c->buttons == 0 && c->pressed == ABIT(TOD_ACT_GAME_PRIMARY));
  FEED(&in, ev_key(TOD_KEY_ESCAPE, 1));
  CHECK(c->pressed & ABIT(TOD_ACT_PAUSE));

  tod_input_new_frame(&in);
  CHECK(c->pressed == 0); /* edges cleared after the frame */
  FEED(&in, ev_key(TOD_KEY_ESCAPE, 0)); /* release before the mouse block */

  /* mouse pointer + buttons are the gameplay reference */
  FEED(&in, ev_mouse_motion(100, 200));
  CHECK(FEQ(c->pointer_x, 100.0f) && FEQ(c->pointer_y, 200.0f));
  FEED(&in, ev_mouse_btn(1, 1, 110, 220));
  CHECK(c->pointer_buttons == 1u);
  CHECK(c->buttons == ABIT(TOD_ACT_GAME_PRIMARY));
  FEED(&in, ev_mouse_btn(3, 1, 110, 220));
  CHECK(c->pointer_buttons == 5u); /* left + right */
  CHECK(c->buttons == (ABIT(TOD_ACT_GAME_PRIMARY) | ABIT(TOD_ACT_GAME_SECONDARY)));
  FEED(&in, ev_mouse_btn(1, 0, 110, 220));
  FEED(&in, ev_mouse_btn(3, 0, 110, 220));
  CHECK(c->pointer_buttons == 0 && c->buttons == 0);
  return 0;
}

/* menu context uses the menu column, edges only */
static int test_menu_context(void)
{
  tod_input in;
  const tod_cmd *c;

  tod_input_init(&in);
  c = tod_input_cmd(&in, 0);
  tod_input_set_context(&in, TOD_CTX_MENU);
  CHECK(in.context == TOD_CTX_MENU);

  FEED(&in, ev_key(TOD_KEY_UP, 1));
  CHECK(c->pressed == ABIT(TOD_ACT_MENU_UP));
  CHECK(c->buttons == 0); /* menu actions never latch as held state */
  FEED(&in, ev_key(TOD_KEY_RETURN, 1));
  CHECK(c->pressed & ABIT(TOD_ACT_MENU_CONFIRM));
  FEED(&in, ev_key(TOD_KEY_ESCAPE, 1));
  CHECK(c->pressed & ABIT(TOD_ACT_MENU_CANCEL));
  tod_input_new_frame(&in);

  /* the real mouse still navigates menus (reference path) */
  FEED(&in, ev_mouse_btn(1, 1, 10, 10));
  CHECK(c->pressed & ABIT(TOD_ACT_MENU_CONFIRM));
  tod_input_new_frame(&in);
  return 0;
}

/* D-003a: touch for menus only — gameplay touch is dropped, counted and
 * never reaches pointer or actions; menu touch drives pointer + tap edges */
static int test_touch_boundary(void)
{
  tod_input in;
  const tod_cmd *c;

  tod_input_init(&in);
  tod_input_set_viewport(&in, 640, 480);
  c = tod_input_cmd(&in, 0);

  /* gameplay: full touch gesture rejected */
  FEED(&in, ev_touch(1, 0.5f, 0.5f));
  FEED(&in, ev_touch(1, 0.6f, 0.5f));
  FEED(&in, ev_touch(0, 0.6f, 0.5f));
  CHECK(in.touch_rejected == 3);
  CHECK(c->pointer_x == 0.0f && c->pointer_y == 0.0f);
  CHECK(c->pointer_buttons == 0);
  CHECK(c->pressed == 0);

  /* menu: pointer tracks the finger, tap = confirm, drag != tap */
  tod_input_set_context(&in, TOD_CTX_MENU);
  FEED(&in, ev_touch(1, 0.5f, 0.5f));
  CHECK(FEQ(c->pointer_x, 320.0f) && FEQ(c->pointer_y, 240.0f));
  CHECK(c->pointer_buttons == 1u);
  FEED(&in, ev_touch(1, 0.62f, 0.5f));
  CHECK(FEQ(c->pointer_x, 396.8f));
  FEED(&in, ev_touch(0, 0.62f, 0.5f));
  CHECK(c->pointer_buttons == 0);
  CHECK(c->pressed == 0); /* moved 12% of the screen: a drag, not a tap */
  FEED(&in, ev_touch(1, 0.10f, 0.10f));
  FEED(&in, ev_touch(0, 0.11f, 0.10f));
  CHECK(c->pressed == ABIT(TOD_ACT_MENU_CONFIRM)); /* small delta = tap */
  tod_input_new_frame(&in);

  /* context switch mid-gesture cancels the touch cleanly (B-010) */
  FEED(&in, ev_touch(1, 0.3f, 0.3f));
  tod_input_set_context(&in, TOD_CTX_GAMEPLAY);
  CHECK(in.touch_active == 0);
  FEED(&in, ev_touch(0, 0.3f, 0.3f));
  CHECK(in.touch_rejected == 4); /* the stray up lands in gameplay */
  return 0;
}

/* 4-seat registry: MKB owns seat 0, pads adopt 1..3, no stealing, explicit
 * session reassignment works, removal frees the seat (coop groundwork) */
static int test_pad_seats(void)
{
  tod_input in;

  tod_input_init(&in);
  CHECK(tod_input_seat_owner(&in, 0) == 0); /* MKB reference */
  CHECK(tod_input_seat_owner(&in, 1) == -1);

  FEED(&in, ev_pad_added(7, "Pad A"));
  FEED(&in, ev_pad_added(8, "Pad B"));
  FEED(&in, ev_pad_added(9, "Pad C"));
  FEED(&in, ev_pad_added(10, "Pad D"));
  CHECK(tod_input_seat_owner(&in, 1) == 0); /* pad slot index 0 */
  CHECK(tod_input_seat_owner(&in, 2) == 1);
  CHECK(tod_input_seat_owner(&in, 3) == 2);
  CHECK(tod_input_pad(&in, 10) != NULL && tod_input_pad(&in, 10)->present);
  CHECK(tod_input_pad(&in, 10)->seat == TOD_SEAT_NONE); /* 4th pad: no seat */

  /* duplicate add of a known id is ignored */
  FEED(&in, ev_pad_added(7, "Pad A"));
  CHECK(tod_input_seat_owner(&in, 1) == 0);

  /* removal frees the seat; a later pad adopts it */
  FEED(&in, ev_pad_removed(8));
  CHECK(tod_input_seat_owner(&in, 2) == -1);
  CHECK(tod_input_cmd(&in, 2) == NULL);
  FEED(&in, ev_pad_added(11, "Pad E"));
  CHECK(tod_input_seat_owner(&in, 2) == 1); /* slot 1 = Pad E */

  /* explicit session reassignment: seat 3 to Pad D (id 10) */
  FEED(&in, ev_pad_removed(9)); /* frees seat 3 */
  CHECK(tod_input_assign_seat(&in, 3, 10) == 0);
  CHECK(tod_input_pad(&in, 10)->seat == 3);
  CHECK(tod_input_seat_owner(&in, 3) == 3); /* slot 3 = Pad D */

  /* guards: seat 0 is MKB-only, unknown pads and occupied seats rejected */
  CHECK(tod_input_assign_seat(&in, 0, 10) == -1);
  CHECK(tod_input_assign_seat(&in, 1, 10) == -1); /* seat 1 owned by Pad A */
  CHECK(tod_input_assign_seat(&in, 2, 999) == -1);
  return 0;
}

/* pad commands: bound actions, deadzone, unowned pads command nothing */
static int test_pad_commands(void)
{
  tod_input in;
  const tod_cmd *s1;

  tod_input_init(&in);
  FEED(&in, ev_pad_added(7, "Pad A"));
  s1 = tod_input_cmd(&in, 1);
  CHECK(s1 != NULL);

  FEED(&in, ev_pad_btn(7, 0, 1)); /* south */
  CHECK(s1->buttons == ABIT(TOD_ACT_GAME_PRIMARY));
  CHECK(s1->pressed == ABIT(TOD_ACT_GAME_PRIMARY));
  FEED(&in, ev_pad_btn(7, 6, 1)); /* start */
  CHECK(s1->buttons == (ABIT(TOD_ACT_GAME_PRIMARY) | ABIT(TOD_ACT_PAUSE)));
  FEED(&in, ev_pad_btn(7, 0, 0));
  CHECK(s1->buttons == ABIT(TOD_ACT_PAUSE));
  tod_input_new_frame(&in);

  /* axes: diagonal clamped to the unit circle, deadzone zeroes small input */
  FEED(&in, ev_pad_axis(7, 0, 32767));
  FEED(&in, ev_pad_axis(7, 1, 32767));
  CHECK(FEQ(s1->move_x, 0.70711f) && FEQ(s1->move_y, 0.70711f));
  CHECK(s1->buttons & ABIT(TOD_ACT_GAME_MOVE));
  FEED(&in, ev_pad_axis(7, 0, 8000)); /* < 0.25 dz */
  FEED(&in, ev_pad_axis(7, 1, 0));
  CHECK(s1->move_x == 0.0f && s1->move_y == 0.0f);
  CHECK(!(s1->buttons & ABIT(TOD_ACT_GAME_MOVE)));
  FEED(&in, ev_pad_axis(7, 0, 16384));
  CHECK(FEQ(s1->move_x, (1.0f / 3.0f) * (0.65f + 0.35f / 3.0f)));
  FEED(&in, ev_pad_axis(7, 0, 0));
  FEED(&in, ev_pad_btn(7, 6, 0)); /* release start */
  tod_input_new_frame(&in);
  CHECK(s1->buttons == 0 && s1->pressed == 0);

  /* unowned pad input claims nothing (ownership rule): fill the seats,
   * then the 4th present pad stays seatless and its buttons are dropped */
  FEED(&in, ev_pad_added(8, "Pad B"));
  FEED(&in, ev_pad_added(9, "Pad C"));
  FEED(&in, ev_pad_added(10, "Pad D"));
  CHECK(tod_input_pad(&in, 10)->seat == TOD_SEAT_NONE);
  FEED(&in, ev_pad_btn(10, 0, 1));
  CHECK(s1->buttons == 0 && s1->pressed == 0);

  /* menu context: dpad + south navigate via the pad binding column */
  tod_input_set_context(&in, TOD_CTX_MENU);
  FEED(&in, ev_pad_btn(7, 11, 1)); /* dpup */
  FEED(&in, ev_pad_btn(7, 0, 1));  /* south */
  CHECK(s1->pressed == (ABIT(TOD_ACT_MENU_UP) | ABIT(TOD_ACT_MENU_CONFIRM)));
  return 0;
}

/* data-driven bindings: INI overrides defaults, unknown names ignored */
static int test_bindings_ini(void)
{
  static const char body[] =
    "[input]\n"
    "pad.deadzone = 0.5\n"
    "key.escape.game = none\n"
    "key.q.game = hero1\n"
    "mouse.middle.menu = pause\n"
    "pad.lshoulder.game = secondary\n";
  tod_input in;
  tod_settings s;
  const tod_cmd *c;
  FILE *f;

  f = fopen("test_input_bindings.ini", "wb");
  CHECK(f != NULL);
  fputs(body, f);
  CHECK(fclose(f) == 0);
  CHECK(tod_settings_load(&s, "test_input_bindings.ini") == 0);

  tod_input_init(&in);
  tod_input_load_bindings(&in, &s);
  c = tod_input_cmd(&in, 0);

  FEED(&in, ev_key(TOD_KEY_ESCAPE, 1));
  CHECK(c->pressed == 0); /* escape unbound in gameplay */
  FEED(&in, ev_key(TOD_KEY_Q, 1));
  CHECK(c->pressed == ABIT(TOD_ACT_HERO_1)); /* rebound to hero select */
  tod_input_new_frame(&in);

  tod_input_set_context(&in, TOD_CTX_MENU);
  FEED(&in, ev_mouse_btn(2, 1, 5, 5)); /* middle */
  CHECK(c->pressed == ABIT(TOD_ACT_PAUSE));
  tod_input_set_context(&in, TOD_CTX_GAMEPLAY);
  tod_input_new_frame(&in);

  FEED(&in, ev_pad_added(7, "Pad A"));
  CHECK(fabsf(in.deadzone - 0.5f) < 1e-6f);
  {
    tod_event ev;

    ev = ev_pad_axis(7, 0, 20000); /* 0.61 > 0.5 dz */
    tod_input_handle_event(&in, &ev);
    CHECK(tod_input_cmd(&in, 1)->move_x > 0.0f);
    ev = ev_pad_axis(7, 0, 16000); /* 0.49 < 0.5 dz */
    tod_input_handle_event(&in, &ev);
    CHECK(tod_input_cmd(&in, 1)->move_x == 0.0f);
    ev = ev_pad_axis(7, 0, 0);
    tod_input_handle_event(&in, &ev);
    ev = ev_pad_btn(7, 9, 1); /* lshoulder */
    tod_input_handle_event(&in, &ev);
    CHECK(tod_input_cmd(&in, 1)->buttons == ABIT(TOD_ACT_GAME_SECONDARY));
  }
  return 0;
}

/* identical event streams produce identical command state (D-005 base) */
static int test_determinism(void)
{
  tod_event seq[12];
  tod_input a, b;
  size_t i;
  int seat;

  seq[0] = ev_key(TOD_KEY_W, 1);
  seq[1] = ev_mouse_motion(32, 64);
  seq[2] = ev_pad_added(7, "Pad A");
  seq[3] = ev_pad_btn(7, 0, 1);
  seq[4] = ev_pad_axis(7, 0, 20000);
  seq[5] = ev_touch(1, 0.5f, 0.5f);
  seq[6] = ev_key(TOD_KEY_ESCAPE, 1);
  seq[7] = ev_mouse_btn(1, 1, 40, 80);
  seq[8] = ev_pad_axis(7, 1, -12000);
  seq[9] = ev_key(TOD_KEY_W, 0);
  seq[10] = ev_mouse_btn(1, 0, 40, 80);
  seq[11] = ev_pad_btn(7, 0, 0);

  tod_input_init(&a);
  tod_input_init(&b);
  tod_input_set_viewport(&a, 800, 600);
  tod_input_set_viewport(&b, 800, 600);
  for (i = 0; i < sizeof seq / sizeof seq[0]; i++) {
    tod_input_handle_event(&a, &seq[i]);
    tod_input_handle_event(&b, &seq[i]);
  }

  CHECK(a.touch_rejected == b.touch_rejected);
  for (seat = 0; seat < TOD_SEATS; seat++) {
    const tod_cmd *ca = tod_input_cmd(&a, seat);
    const tod_cmd *cb = tod_input_cmd(&b, seat);
    CHECK((ca == NULL) == (cb == NULL));
    if (ca) {
      CHECK(ca->buttons == cb->buttons);
      CHECK(ca->pressed == cb->pressed);
      CHECK(ca->move_x == cb->move_x && ca->move_y == cb->move_y);
      CHECK(ca->pointer_x == cb->pointer_x && ca->pointer_y == cb->pointer_y);
      CHECK(ca->pointer_buttons == cb->pointer_buttons);
    }
  }
  return 0;
}

static int test_gate_regressions(void);

int main(void)
{
  CHECK(test_names() == 0);
  CHECK(test_mkb_reference() == 0);
  CHECK(test_menu_context() == 0);
  CHECK(test_touch_boundary() == 0);
  CHECK(test_pad_seats() == 0);
  CHECK(test_pad_commands() == 0);
  CHECK(test_bindings_ini() == 0);
  CHECK(test_determinism() == 0);
  CHECK(test_gate_regressions() == 0);
  return 0;
}

/* pre-commit gate regressions (gpt-6.1-sol review 2026-11-17): shared-action
 * holds, cross-context releases, pad-slot reuse after removal, second touch
 * fingers and unbound dpad directions */
static int test_gate_regressions(void)
{
  tod_input in;
  const tod_cmd *c;

  /* 1. two controls on one action: releasing one keeps the other held */
  tod_input_init(&in);
  c = tod_input_cmd(&in, 0);
  FEED(&in, ev_key(TOD_KEY_RETURN, 1));
  FEED(&in, ev_mouse_btn(1, 1, 5, 5));
  CHECK(c->buttons == ABIT(TOD_ACT_GAME_PRIMARY));
  FEED(&in, ev_key(TOD_KEY_RETURN, 0));
  CHECK(c->buttons == ABIT(TOD_ACT_GAME_PRIMARY)); /* mouse still held */
  FEED(&in, ev_mouse_btn(1, 0, 5, 5));
  CHECK(c->buttons == 0);
  /* W+D share MOVE: releasing W keeps the move hold and its direction */
  tod_input_new_frame(&in);
  FEED(&in, ev_key(TOD_KEY_W, 1));
  FEED(&in, ev_key(TOD_KEY_D, 1));
  CHECK(c->buttons & ABIT(TOD_ACT_GAME_MOVE));
  FEED(&in, ev_key(TOD_KEY_W, 0));
  CHECK(c->buttons & ABIT(TOD_ACT_GAME_MOVE));
  CHECK(FEQ(c->move_x, 1.0f) && FEQ(c->move_y, 0.0f));
  FEED(&in, ev_key(TOD_KEY_D, 0));
  CHECK(!(c->buttons & ABIT(TOD_ACT_GAME_MOVE)));

  /* 2. release in the other context cannot leave a stuck hold */
  FEED(&in, ev_key(TOD_KEY_S, 1));
  CHECK(c->buttons & ABIT(TOD_ACT_GAME_MOVE));
  tod_input_set_context(&in, TOD_CTX_MENU);
  FEED(&in, ev_key(TOD_KEY_S, 0));
  tod_input_set_context(&in, TOD_CTX_GAMEPLAY);
  CHECK(c->buttons == 0);
  CHECK(c->move_x == 0.0f && c->move_y == 0.0f);

  /* 3. pad slot reuse after removal starts from zero movement */
  {
    tod_event ev = ev_pad_axis(7, 0, 20000);
    FEED(&in, ev_pad_added(7, "Pad A"));
    tod_input_handle_event(&in, &ev); /* stick tilted before the pad leaves */
    CHECK(tod_input_cmd(&in, 1)->move_x > 0.0f);
    FEED(&in, ev_pad_removed(7));
    FEED(&in, ev_pad_added(8, "Pad A2")); /* reuses the cleared slot */
    c = tod_input_cmd(&in, 1);
    CHECK(c != NULL && c->move_x == 0.0f && c->move_y == 0.0f);
    CHECK(c->buttons == 0);
  }

  /* 4. only the first touch finger steers the menu pointer */
  c = tod_input_cmd(&in, 0); /* back to the MKB seat */
  tod_input_new_frame(&in); /* clean edge slate for the tap checks */
  tod_input_set_viewport(&in, 1000, 1000);
  tod_input_set_context(&in, TOD_CTX_MENU);
  {
    tod_event a, b;
    memset(&a, 0, sizeof a);
    a.type = TOD_EV_TOUCH;
    a.down = 1;
    a.touch_device_id = 1;
    a.touch_finger_id = 0;
    a.fx = 0.2f;
    a.fy = 0.2f;
    tod_input_handle_event(&in, &a);
    memset(&b, 0, sizeof b);
    b.type = TOD_EV_TOUCH;
    b.down = 1;
    b.touch_device_id = 1;
    b.touch_finger_id = 5;
    b.fx = 0.9f;
    b.fy = 0.9f;
    tod_input_handle_event(&in, &b);
    CHECK(FEQ(c->pointer_x, 200.0f) && FEQ(c->pointer_y, 200.0f));
    b.down = 0; /* second finger up must not confirm-cancel the gesture */
    tod_input_handle_event(&in, &b);
    CHECK(c->pressed == 0);
    a.down = 0; /* real finger up: small delta -> tap confirm */
    tod_input_handle_event(&in, &a);
    CHECK(c->pressed == ABIT(TOD_ACT_MENU_CONFIRM));
  }
  tod_input_set_context(&in, TOD_CTX_GAMEPLAY);

  /* 5. dpad rebound away from move no longer moves */
  {
    static const char ini[] = "[input]\npad.dpup.game = none\n";
    tod_settings s;
    FILE *f = fopen("test_input_regr.ini", "wb");
    CHECK(f != NULL);
    fputs(ini, f);
    CHECK(fclose(f) == 0);
    CHECK(tod_settings_load(&s, "test_input_regr.ini") == 0);
    tod_input_load_bindings(&in, &s);
    FEED(&in, ev_pad_btn(7, 11, 1)); /* dpup, now unbound for gameplay */
    c = tod_input_cmd(&in, 1);
    CHECK(c->move_x == 0.0f && c->move_y == 0.0f);
    CHECK(!(c->buttons & ABIT(TOD_ACT_GAME_MOVE)));
    FEED(&in, ev_pad_btn(7, 11, 0));
  }

  /* 6. menu interactions of other controls cannot drop gameplay holds */
  tod_input_init(&in);
  c = tod_input_cmd(&in, 0);
  FEED(&in, ev_key(TOD_KEY_RETURN, 1)); /* gameplay hold PRIMARY */
  tod_input_set_context(&in, TOD_CTX_MENU);
  FEED(&in, ev_mouse_btn(1, 1, 5, 5)); /* menu press: acquires no hold */
  FEED(&in, ev_mouse_btn(1, 0, 5, 5)); /* menu release: must not clear it */
  CHECK(c->buttons == ABIT(TOD_ACT_GAME_PRIMARY));
  tod_input_set_context(&in, TOD_CTX_GAMEPLAY);

  /* 7. rebinding a held control still releases its original hold */
  FEED(&in, ev_key(TOD_KEY_W, 1)); /* MOVE acquired under the old binding */
  CHECK(c->buttons & ABIT(TOD_ACT_GAME_MOVE));
  {
    static const char ini2[] = "[input]\nkey.w.game = none\n";
    tod_settings s2;
    FILE *f2 = fopen("test_input_regr2.ini", "wb");
    CHECK(f2 != NULL);
    fputs(ini2, f2);
    CHECK(fclose(f2) == 0);
    CHECK(tod_settings_load(&s2, "test_input_regr2.ini") == 0);
    tod_input_load_bindings(&in, &s2);
    FEED(&in, ev_key(TOD_KEY_W, 0)); /* release after the unbind */
    CHECK(!(c->buttons & ABIT(TOD_ACT_GAME_MOVE)));
  }

  /* Wheel events accumulate until consumed, including across input frames. */
  tod_input_init(&in);
  {
    tod_event wheel = {0};
    wheel.type = TOD_EV_MOUSE_WHEEL;
    wheel.value = 3;
    CHECK(tod_input_handle_event(&in, &wheel) == 1);
    tod_input_new_frame(&in);
    wheel.value = -1;
    CHECK(tod_input_handle_event(&in, &wheel) == 1);
    CHECK(tod_input_take_wheel(&in) == 2);
    CHECK(tod_input_take_wheel(&in) == 0);
  }

  /* 8. same-frame key/mouse down+up latches per-frame pressed flags */
  tod_input_init(&in);
  FEED(&in, ev_key(TOD_KEY_I, 1));
  FEED(&in, ev_key(TOD_KEY_I, 0));
  FEED(&in, ev_mouse_btn(1, 1, 10, 10));
  FEED(&in, ev_mouse_btn(1, 0, 10, 10));
  CHECK(in.key_pressed[TOD_KEY_I] == 1);
  CHECK((in.mouse_pressed & 1u) != 0u);
  tod_input_new_frame(&in);
  CHECK(in.key_pressed[TOD_KEY_I] == 0);
  CHECK(in.mouse_pressed == 0u);

  return 0;
}
