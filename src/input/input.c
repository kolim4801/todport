/* SPDX-License-Identifier: GPL-3.0-or-later */
/* input (L0-4): neutral-event -> per-seat command construction. Seat 0 is
 * the mouse+KB reference (D-003c); pads hotplug into seats 1..3 and never
 * steal occupied ones (ARCHITECTURE.md ownership rule); touch acts only in
 * the menu context and is rejected+counted in gameplay (D-003a, B-010).
 * Everything is fixed-size bookkeeping (D-006) and a pure function of the
 * event stream — the L0-5 replay gate builds on that. */
#include "input/input.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

const char *tod_input_component(void)
{
  return "input";
}

/* --- Actions -------------------------------------------------------------- */

static const char *const g_act_names[TOD_ACT_COUNT] = {
  "none",
  "menu_up", "menu_down", "menu_left", "menu_right",
  "menu_confirm", "menu_cancel",
  "pause", "hero1", "hero2", "hero3", "hero4",
  "move", "primary", "secondary",
};

const char *tod_action_name(tod_action a)
{
  if ((int)a <= 0 || (int)a >= (int)TOD_ACT_COUNT)
    return NULL;
  return g_act_names[a];
}

tod_action tod_action_from_name(const char *name)
{
  int i;

  for (i = 0; i < (int)TOD_ACT_COUNT; i++)
    if (strcmp(g_act_names[i], name) == 0)
      return (tod_action)i;
  return TOD_ACT_NONE;
}

#define ACT_BIT(a) (1u << (a))

/* --- Init / defaults ------------------------------------------------------- */

static void key_dir(tod_key k, float *dx, float *dy)
{
  switch (k) {
  case TOD_KEY_UP:
  case TOD_KEY_W:    *dy -= 1.0f; break;
  case TOD_KEY_DOWN:
  case TOD_KEY_S:    *dy += 1.0f; break;
  case TOD_KEY_LEFT:
  case TOD_KEY_A:    *dx -= 1.0f; break;
  case TOD_KEY_RIGHT:
  case TOD_KEY_D:    *dx += 1.0f; break;
  default: break;
  }
}

static void set_defaults(tod_input *in)
{
  memset(in, 0, sizeof *in);
  in->context = TOD_CTX_GAMEPLAY;
  in->deadzone = 0.25f;

  /* keyboard: arrows+WASD move, return/escape as in the reference scheme */
  in->key_menu_act[TOD_KEY_UP] = TOD_ACT_MENU_UP;
  in->key_game_act[TOD_KEY_UP] = TOD_ACT_GAME_MOVE;
  in->key_menu_act[TOD_KEY_DOWN] = TOD_ACT_MENU_DOWN;
  in->key_game_act[TOD_KEY_DOWN] = TOD_ACT_GAME_MOVE;
  in->key_menu_act[TOD_KEY_LEFT] = TOD_ACT_MENU_LEFT;
  in->key_game_act[TOD_KEY_LEFT] = TOD_ACT_GAME_MOVE;
  in->key_menu_act[TOD_KEY_RIGHT] = TOD_ACT_MENU_RIGHT;
  in->key_game_act[TOD_KEY_RIGHT] = TOD_ACT_GAME_MOVE;
  in->key_menu_act[TOD_KEY_W] = TOD_ACT_MENU_UP;
  in->key_game_act[TOD_KEY_W] = TOD_ACT_GAME_MOVE;
  in->key_menu_act[TOD_KEY_A] = TOD_ACT_MENU_LEFT;
  in->key_game_act[TOD_KEY_A] = TOD_ACT_GAME_MOVE;
  in->key_menu_act[TOD_KEY_S] = TOD_ACT_MENU_DOWN;
  in->key_game_act[TOD_KEY_S] = TOD_ACT_GAME_MOVE;
  in->key_menu_act[TOD_KEY_D] = TOD_ACT_MENU_RIGHT;
  in->key_game_act[TOD_KEY_D] = TOD_ACT_GAME_MOVE;
  in->key_menu_act[TOD_KEY_RETURN] = TOD_ACT_MENU_CONFIRM;
  in->key_game_act[TOD_KEY_RETURN] = TOD_ACT_GAME_PRIMARY;
  in->key_menu_act[TOD_KEY_ESCAPE] = TOD_ACT_MENU_CANCEL;
  in->key_game_act[TOD_KEY_ESCAPE] = TOD_ACT_PAUSE;

  /* mouse reference path: left confirms/attacks, right cancels/alters */
  in->mouse_menu_act[0] = TOD_ACT_MENU_CONFIRM;
  in->mouse_game_act[0] = TOD_ACT_GAME_PRIMARY;
  in->mouse_menu_act[2] = TOD_ACT_MENU_CANCEL;
  in->mouse_game_act[2] = TOD_ACT_GAME_SECONDARY;

  /* pad: south/east mirror the mouse pair, dpad navigates, start pauses */
  in->pad_menu_act[0] = TOD_ACT_MENU_CONFIRM;
  in->pad_game_act[0] = TOD_ACT_GAME_PRIMARY;
  in->pad_menu_act[1] = TOD_ACT_MENU_CANCEL;
  in->pad_game_act[1] = TOD_ACT_GAME_SECONDARY;
  in->pad_menu_act[11] = TOD_ACT_MENU_UP;
  in->pad_menu_act[12] = TOD_ACT_MENU_DOWN;
  in->pad_menu_act[13] = TOD_ACT_MENU_LEFT;
  in->pad_menu_act[14] = TOD_ACT_MENU_RIGHT;
  in->pad_game_act[6] = TOD_ACT_PAUSE; /* start */
  in->pad_menu_act[6] = TOD_ACT_PAUSE;
}

void tod_input_init(tod_input *in)
{
  set_defaults(in);
  in->focused = true;
}

void tod_input_set_viewport(tod_input *in, int w, int h)
{
  if (w > 0 && h > 0) {
    in->viewport_w = w;
    in->viewport_h = h;
  }
}

/* Drops all gameplay-derived state (holds, edges, vectors). Physical truth
 * (key_held, pointer, mouse_buttons) and the seat registry survive — used
 * on gameplay entry so menus cannot leak input state into the game. */
static void clear_gameplay_state(tod_input *in)
{
  int i;

  memset(in->mkb_hold, 0, sizeof in->mkb_hold);
  memset(in->key_hold_act, 0, sizeof in->key_hold_act);
  memset(in->mouse_hold_act, 0, sizeof in->mouse_hold_act);
  /* key_held goes too: keys pressed inside menus were never gameplay
   * presses and must not re-materialise as movement on the next keystroke */
  memset(in->key_held, 0, sizeof in->key_held);
  memset(in->key_pressed, 0, sizeof in->key_pressed);
  in->mouse_pressed = 0;
  in->mkb.buttons = 0;
  in->mkb.pressed = 0;
  in->mkb.move_x = in->mkb.move_y = 0.0f;
  for (i = 0; i < TOD_PADS; i++) {
    memset(&in->pad_cmd[i], 0, sizeof in->pad_cmd[i]);
    memset(&in->pad_hold[i], 0, sizeof in->pad_hold[i]);
    memset(in->pad_btn_hold_act[i], 0, sizeof in->pad_btn_hold_act[i]);
    memset(&in->pad_dp_held[i], 0, sizeof in->pad_dp_held[i]);
    in->pad_axis_x[i] = in->pad_axis_y[i] = 0.0f;
  }
}

/* Full transient reset: additionally drops the physical mirror because its
 * truth is unknown (focus loss, event loss). Seats and devices survive. */
static void input_reset_transient(tod_input *in)
{
  clear_gameplay_state(in);
  in->mouse_buttons = 0;
  in->mouse_pressed = 0;
  in->mkb.pointer_buttons = 0;
  in->touch_active = 0;
}

static void cancel_touch(tod_input *in)
{
  /* an in-flight touch gesture never leaks across a context switch
   * (B-010 groundwork); a physically held mouse button is not touch and
   * keeps its bit */
  if (!in->touch_active)
    return;
  in->touch_active = 0;
  if ((in->mouse_buttons & 1u) == 0)
    in->mkb.pointer_buttons &= ~1u;
}

void tod_input_set_context(tod_input *in, tod_input_context ctx)
{
  if (in->context == ctx)
    return;
  in->context = ctx;
  if (ctx == TOD_CTX_GAMEPLAY) {
    /* gameplay entry starts from a clean input slate: no hold, vector or
     * edge picked up inside menus may survive the transition */
    clear_gameplay_state(in);
  }
  cancel_touch(in);
}

/* --- Command helpers ------------------------------------------------------- */

static void recompute_mkb_move(tod_input *in)
{
  float dx = 0.0f, dy = 0.0f;
  int k;

  for (k = 1; k < (int)TOD_KEY_COUNT; k++) {
    if (in->key_held[k] && in->key_game_act[k] == TOD_ACT_GAME_MOVE) {
      float kx = 0.0f, ky = 0.0f;
      key_dir((tod_key)k, &kx, &ky);
      dx += kx;
      dy += ky;
    }
  }
  if (dx * dx + dy * dy > 1.0f) {
    float len = sqrtf(dx * dx + dy * dy);
    dx /= len;
    dy /= len;
  }
  in->mkb.move_x = dx;
  in->mkb.move_y = dy;
  /* the MOVE bit follows the vector so rebinds cannot leave it stale */
  if (dx != 0.0f || dy != 0.0f)
    in->mkb.buttons |= ACT_BIT(TOD_ACT_GAME_MOVE);
  else
    in->mkb.buttons &= ~ACT_BIT(TOD_ACT_GAME_MOVE);
}

/* Applies one bound action to a command block: menu edges latch into
 * pressed; gameplay holds are reference-counted per action, and each
 * control remembers which action it acquired — so releases drop exactly
 * their own hold regardless of context switches or mid-hold rebinds, and
 * several controls on one action do not clear each other. */
static void apply_action(tod_input *in, tod_cmd *cmd, uint8_t *hold_ref,
                         uint8_t *held_slot, tod_action menu_act,
                         tod_action game_act, int down)
{
  if (down) {
    if (in->context == TOD_CTX_MENU) {
      if (menu_act != TOD_ACT_NONE)
        cmd->pressed |= ACT_BIT(menu_act);
    } else if (game_act != TOD_ACT_NONE) {
      cmd->pressed |= ACT_BIT(game_act);
      if (hold_ref[game_act] < 255)
        hold_ref[game_act]++;
      if (hold_ref[game_act] == 1)
        cmd->buttons |= ACT_BIT(game_act);
      *held_slot = (uint8_t)game_act;
    }
  } else {
    tod_action held = (tod_action)*held_slot;

    if (held != TOD_ACT_NONE && hold_ref[held] > 0 && --hold_ref[held] == 0)
      cmd->buttons &= ~ACT_BIT(held);
    *held_slot = (uint8_t)TOD_ACT_NONE;
  }
}

/* Move vector per pad: dpad directions bound to move + the left-stick axes
 * through a radial deadzone, clamped to the unit circle. */
static void recompute_pad_move(tod_input *in, int idx)
{
  float dx = 0.0f, dy = 0.0f, x, y, len, scale, dz = in->deadzone;

  if (in->pad_dp_held[idx][0])
    dy -= 1.0f;
  if (in->pad_dp_held[idx][1])
    dy += 1.0f;
  if (in->pad_dp_held[idx][2])
    dx -= 1.0f;
  if (in->pad_dp_held[idx][3])
    dx += 1.0f;

  x = in->pad_axis_x[idx];
  y = in->pad_axis_y[idx];
  len = sqrtf(x * x + y * y);
  if (len > dz) {
    float t = (len - dz) / (1.0f - dz);
    scale = t * (0.65f + 0.35f * t) / len;
    dx += x * scale;
    dy += y * scale;
  }
  len = sqrtf(dx * dx + dy * dy);
  if (len > 1.0f) {
    dx /= len;
    dy /= len;
  }
  in->pad_cmd[idx].move_x = dx;
  in->pad_cmd[idx].move_y = dy;
  if (dx != 0.0f || dy != 0.0f)
    in->pad_cmd[idx].buttons |= ACT_BIT(TOD_ACT_GAME_MOVE);
  else
    in->pad_cmd[idx].buttons &= ~ACT_BIT(TOD_ACT_GAME_MOVE);
}

/* --- Seat registry ---------------------------------------------------------- */

static int pad_find(const tod_input *in, uint32_t id)
{
  int i;

  for (i = 0; i < TOD_PADS; i++)
    if (in->pads[i].present && in->pads[i].id == id)
      return i;
  return -1;
}

static int seat_free(const tod_input *in, int seat)
{
  int i;

  if (seat == TOD_SEAT_MKB)
    return 0; /* permanently the mouse+KB reference seat */
  for (i = 0; i < TOD_PADS; i++)
    if (in->pads[i].present && in->pads[i].seat == seat)
      return 0;
  return 1;
}

static int adopt_seat(const tod_input *in)
{
  int seat;

  for (seat = 1; seat < TOD_SEATS; seat++)
    if (seat_free(in, seat))
      return seat;
  return TOD_SEAT_NONE;
}

const tod_pad_info *tod_input_pad(const tod_input *in, uint32_t pad_id)
{
  int idx = pad_find(in, pad_id);

  return idx < 0 ? NULL : &in->pads[idx];
}

int tod_input_seat_owner(const tod_input *in, int seat)
{
  int i;

  if (seat < 0 || seat >= TOD_SEATS)
    return -1;
  if (seat == TOD_SEAT_MKB)
    return 0;
  for (i = 0; i < TOD_PADS; i++)
    if (in->pads[i].present && in->pads[i].seat == seat)
      return i;
  return -1;
}

int tod_input_assign_seat(tod_input *in, int seat, uint32_t pad_id)
{
  int idx = pad_find(in, pad_id);

  if (idx < 0 || seat <= TOD_SEAT_MKB || seat >= TOD_SEATS ||
      !seat_free(in, seat))
    return -1;
  in->pads[idx].seat = seat;
  return 0;
}

/* --- Event handling ---------------------------------------------------------- */

static void remove_pad(tod_input *in, int idx)
{
  tod_log(TOD_LOG_INFO, "input: \"%s\" left seat %d", in->pads[idx].name,
          in->pads[idx].seat);
  memset(&in->pads[idx], 0, sizeof in->pads[idx]);
  memset(&in->pad_cmd[idx], 0, sizeof in->pad_cmd[idx]);
  memset(&in->pad_dp_held[idx], 0, sizeof in->pad_dp_held[idx]);
  memset(&in->pad_hold[idx], 0, sizeof in->pad_hold[idx]);
  memset(in->pad_btn_hold_act[idx], 0, sizeof in->pad_btn_hold_act[idx]);
  in->pad_axis_x[idx] = in->pad_axis_y[idx] = 0.0f; /* slot reusable */
}

static void handle_key(tod_input *in, const tod_event *ev)
{
  tod_key k = (tod_key)ev->code;

  if (k <= TOD_KEY_UNKNOWN || k >= TOD_KEY_COUNT)
    return;
  if (ev->down)
    in->key_pressed[k] = 1;
  in->key_held[k] = (uint8_t)(ev->down ? 1 : 0);
  apply_action(in, &in->mkb, in->mkb_hold, &in->key_hold_act[k],
               (tod_action)in->key_menu_act[k],
               (tod_action)in->key_game_act[k], ev->down);
  /* movement is gameplay state: menu keystrokes must not build vectors */
  if (in->context == TOD_CTX_GAMEPLAY) {
    recompute_mkb_move(in);
  } else {
    in->mkb.move_x = 0.0f;
    in->mkb.move_y = 0.0f;
    in->mkb.buttons &= ~ACT_BIT(TOD_ACT_GAME_MOVE);
  }
}

static void handle_mouse_button(tod_input *in, const tod_event *ev)
{
  int idx = ev->code - 1; /* 1 left / 2 middle / 3 right */
  uint32_t bit;

  if (idx < 0 || idx > 2)
    return;
  bit = 1u << idx;
  if (ev->down) {
    in->mouse_buttons |= bit;
    in->mouse_pressed |= bit;
  } else
    in->mouse_buttons &= ~bit;
  in->mkb.pointer_x = (float)ev->x;
  in->mkb.pointer_y = (float)ev->y;
  apply_action(in, &in->mkb, in->mkb_hold, &in->mouse_hold_act[idx],
               (tod_action)in->mouse_menu_act[idx],
               (tod_action)in->mouse_game_act[idx], ev->down);
  /* pointer_buttons mirrors the physical mouse in both contexts; bit 1 is
   * shared with an active menu touch, which keeps it while held */
  if (ev->down)
    in->mkb.pointer_buttons |= bit;
  else if (idx != 0 || !in->touch_active)
    in->mkb.pointer_buttons &= ~bit;
}

static void handle_touch(tod_input *in, const tod_event *ev)
{
  if (in->context != TOD_CTX_MENU) {
    /* D-003a: touch for menus only — gameplay touch is dropped, counted
     * for the gate, and never reaches pointer or actions (B-010) */
    in->touch_rejected++;
    return;
  }
  if (!in->touch_active) {
    if (!ev->down || ev->motion)
      return; /* stray release or orphaned continuation without a contact */
    /* first finger wins; additional fingers of the same or another touch
     * device must not move the pointer or end the active gesture */
    in->touch_active = 1;
    in->touch_device = ev->touch_device_id;
    in->touch_finger = ev->touch_finger_id;
    in->touch_start_fx = ev->fx;
    in->touch_start_fy = ev->fy;
    in->touch_last_fx = ev->fx;
    in->touch_last_fy = ev->fy;
    in->touch_travel = 0.0f;
    in->mkb.pointer_x = ev->fx * (float)in->viewport_w;
    in->mkb.pointer_y = ev->fy * (float)in->viewport_h;
    in->mkb.pointer_buttons |= 1u; /* touch acts as the menu pointer */
    return;
  }
  if (ev->touch_device_id != in->touch_device ||
      ev->touch_finger_id != in->touch_finger)
    return; /* not the tracked finger */
  if (ev->down) {
    float mx = ev->fx - in->touch_last_fx, my = ev->fy - in->touch_last_fy;

    in->touch_travel += sqrtf(mx * mx + my * my);
    in->touch_last_fx = ev->fx;
    in->touch_last_fy = ev->fy;
    in->mkb.pointer_x = ev->fx * (float)in->viewport_w;
    in->mkb.pointer_y = ev->fy * (float)in->viewport_h;
  } else {
    float dx = ev->fx - in->touch_start_fx, dy = ev->fy - in->touch_start_fy;
    in->touch_active = 0;
    /* the release position is the last truthful pointer position, even
     * when no motion event sat between down and up */
    in->mkb.pointer_x = ev->fx * (float)in->viewport_w;
    in->mkb.pointer_y = ev->fy * (float)in->viewport_h;
    /* bit 1 is shared with a physically held left mouse button */
    if ((in->mouse_buttons & 1u) == 0)
      in->mkb.pointer_buttons &= ~1u;
    /* a tap never travelled: dragging away and back must not confirm */
    if (dx * dx + dy * dy <= 0.0036f && in->touch_travel <= 0.06f)
      in->mkb.pressed |= ACT_BIT(TOD_ACT_MENU_CONFIRM);
  }
}

static void handle_pad(tod_input *in, const tod_event *ev)
{
  int idx = pad_find(in, ev->device);
  int dp = ev->code - 11; /* dpup..dpright for movement reconstruction */

  if (idx < 0 || in->pads[idx].seat == TOD_SEAT_NONE)
    return; /* unowned pads command nothing (ARCHITECTURE.md ownership) */
  if (ev->type == TOD_EV_PAD_BUTTON) {
    if (ev->code < 0 || ev->code >= TOD_PAD_BUTTONS)
      return;
    /* dpad directions feed movement only while actually bound to move —
     * rebindings must not leave phantom movement sources */
    if (dp >= 0 && dp < 4 && in->pad_game_act[ev->code] == TOD_ACT_GAME_MOVE)
      in->pad_dp_held[idx][dp] = (uint8_t)(ev->down ? 1 : 0);
    apply_action(in, &in->pad_cmd[idx], in->pad_hold[idx],
                 &in->pad_btn_hold_act[idx][ev->code],
                 (tod_action)in->pad_menu_act[ev->code],
                 (tod_action)in->pad_game_act[ev->code], ev->down);
  } else if (ev->type == TOD_EV_PAD_AXIS) {
    if (ev->code == 0)
      in->pad_axis_x[idx] = (float)ev->value / 32768.0f;
    else if (ev->code == 1)
      in->pad_axis_y[idx] = (float)ev->value / 32768.0f;
    else
      return; /* right stick / triggers: later slices, RE-pending */
  }
  /* movement is gameplay state in both paths: menu events must never build
   * vectors or set the MOVE bit */
  if (in->context == TOD_CTX_GAMEPLAY)
    recompute_pad_move(in, idx);
  else {
    in->pad_cmd[idx].move_x = 0.0f;
    in->pad_cmd[idx].move_y = 0.0f;
    in->pad_cmd[idx].buttons &= ~ACT_BIT(TOD_ACT_GAME_MOVE);
  }
}

int32_t tod_input_take_wheel(tod_input *in)
{
  int32_t wheel = in->wheel_y;
  in->wheel_y = 0;
  return wheel;
}

int tod_input_handle_event(tod_input *in, const tod_event *ev)
{
  switch (ev->type) {
  case TOD_EV_KEY:
    handle_key(in, ev);
    return 1;
  case TOD_EV_MOUSE_BUTTON:
    handle_mouse_button(in, ev);
    return 1;
  case TOD_EV_MOUSE_MOTION:
    in->mouse_x = (float)ev->x;
    in->mouse_y = (float)ev->y;
    in->mkb.pointer_x = in->mouse_x;
    in->mkb.pointer_y = in->mouse_y;
    return 1;
  case TOD_EV_MOUSE_WHEEL: {
    int64_t sum = (int64_t)in->wheel_y + (int64_t)ev->value;
    if (sum > INT32_MAX) sum = INT32_MAX;
    if (sum < INT32_MIN) sum = INT32_MIN;
    in->wheel_y = (int32_t)sum;
    return 1;
  }
  case TOD_EV_TOUCH:
    handle_touch(in, ev);
    return 1;
  case TOD_EV_PAD_ADDED: {
    int i, slot = -1;

    if (pad_find(in, ev->device) >= 0)
      return 0; /* id reuse: keep the first registration */
    for (i = 0; i < TOD_PADS; i++)
      if (!in->pads[i].present) {
        slot = i;
        break;
      }
    if (slot < 0)
      return 0; /* more than TOD_PADS devices: out of scope for 4 seats */
    in->pads[slot].present = 1;
    in->pads[slot].id = ev->device;
    snprintf(in->pads[slot].name, sizeof in->pads[slot].name, "%s", ev->name);
    in->pad_event = 1;
    snprintf(in->pad_event_name, sizeof in->pad_event_name, "%s", in->pads[slot].name);
    in->pads[slot].seat = adopt_seat(in);
    tod_log(TOD_LOG_INFO, "input: \"%s\" adopted seat %d", in->pads[slot].name,
            in->pads[slot].seat);
    return 1;
  }
  case TOD_EV_PAD_REMOVED: {
    int idx = pad_find(in, ev->device);

    if (idx < 0)
      return 0;
    in->pad_event = -1;
    snprintf(in->pad_event_name, sizeof in->pad_event_name, "%s", in->pads[idx].name);
    remove_pad(in, idx);
    return 1; /* the seat frees with the device */
  }
  case TOD_EV_FOCUS:
    in->focused = ev->down != 0;
    /* releases outside the window are invisible: on focus loss nothing we
     * believe held can be trusted anymore */
    if (!ev->down)
      input_reset_transient(in);
    return 1;
  case TOD_EV_PAD_BUTTON:
  case TOD_EV_PAD_AXIS:
    handle_pad(in, ev);
    return 1;
  default:
    return 0;
  }
}

void tod_input_pump(tod_input *in)
{
  tod_event ev;

  while (tod_event_poll(&ev))
    tod_input_handle_event(in, &ev);
  if (tod_event_overflow()) {
    /* events were lost: fail safe to "nothing held" — a ghost hold is the
     * one state this layer must never synthesise (D-005 groundwork). Lost
     * pad removals are recovered against the platform's open-controller
     * ground truth so seats cannot stay blocked by dead devices. */
    uint32_t alive[TOD_PADS];
    size_t n = tod_event_pads(alive, TOD_PADS);
    int i, j, found;

    tod_log(TOD_LOG_WARN, "input: event loss — resetting input (fail-safe)");
    input_reset_transient(in);
    for (i = 0; i < TOD_PADS; i++) {
      if (!in->pads[i].present)
        continue;
      found = 0;
      for (j = 0; j < (int)n; j++)
        if (in->pads[i].id == alive[j]) {
          found = 1;
          break;
        }
      if (!found)
        remove_pad(in, i); /* frees the seat for the next adopter */
    }
    /* a lost PAD_ADDED is recoverable too: register still-open controllers
     * the registry does not know yet (they adopt a free seat again) */
    for (j = 0; j < (int)n; j++) {
      if (pad_find(in, alive[j]) >= 0)
        continue;
      for (i = 0; i < TOD_PADS; i++)
        if (!in->pads[i].present) {
          tod_event add;
          const char *nm = tod_event_pad_name(alive[j]);

          memset(&add, 0, sizeof add);
          add.type = TOD_EV_PAD_ADDED;
          add.device = alive[j];
          snprintf(add.name, sizeof add.name, "%s", nm ? nm : "controller");
          tod_input_handle_event(in, &add);
          break;
        }
    }
  }
}

const tod_cmd *tod_input_cmd(const tod_input *in, int seat)
{
  int i;

  if (seat < 0 || seat >= TOD_SEATS)
    return NULL;
  if (seat == TOD_SEAT_MKB)
    return &in->mkb;
  for (i = 0; i < TOD_PADS; i++)
    if (in->pads[i].present && in->pads[i].seat == seat)
      return &in->pad_cmd[i];
  return NULL;
}

void tod_input_new_frame(tod_input *in)
{
  int i;

  in->mkb.pressed = 0;
  memset(in->key_pressed, 0, sizeof in->key_pressed);
  in->mouse_pressed = 0;
  for (i = 0; i < TOD_PADS; i++)
    in->pad_cmd[i].pressed = 0;
}

/* --- Data-driven bindings ----------------------------------------------------- */

static void bind_column(uint8_t *table, size_t table_len, size_t index,
                        const char *value)
{
  tod_action act = tod_action_from_name(value);

  if (index >= table_len)
    return;
  if (act == TOD_ACT_NONE && strcmp(value, "none") != 0) {
    /* documented contract: unknown actions are skipped — a typo must not
     * silently unbind a working control */
    tod_log(TOD_LOG_WARN, "input: unknown action \"%s\" — binding kept",
            value);
    return;
  }
  table[index] = (uint8_t)act; /* explicit "none" unbinds */
}

/* Resolves the ".menu"/".game" column suffix to the binding table; NULL
 * for unknown columns (typos must not fall through to the game column). */
static uint8_t *bind_target(uint8_t *menu_col, uint8_t *game_col,
                            const char *suffix)
{
  if (strcmp(suffix, "menu") == 0)
    return menu_col;
  if (strcmp(suffix, "game") == 0)
    return game_col;
  tod_log(TOD_LOG_WARN, "input: unknown binding column \"%s\" — skipped",
          suffix);
  return NULL;
}

static void load_bindings(tod_input *in, const tod_settings *s)
{
  size_t i;

  for (i = 0; i < s->count; i++) {
    const char *k = s->items[i].key, *dot;
    const char *v = s->items[i].value;
    int n;

    if (strcmp(k, "input.pad.deadzone") == 0) {
      float dz = (float)strtod(v, NULL);
      if (dz >= 0.0f && dz < 0.9f)
        in->deadzone = dz;
    } else if (strncmp(k, "input.key.", 10) == 0) {
      char name[TOD_SETTINGS_KEY_MAX];
      tod_key key;
      uint8_t *tbl;
      n = sscanf(k + 10, "%63[^.].%*s", name);
      dot = strrchr(k + 10, '.');
      if (n == 1 && dot) {
        key = tod_key_from_name(name);
        tbl = bind_target(in->key_menu_act, in->key_game_act, dot + 1);
        if (key != TOD_KEY_UNKNOWN && tbl)
          bind_column(tbl, TOD_KEY_COUNT, key, v);
      }
    } else if (strncmp(k, "input.pad.", 10) == 0) {
      char name[TOD_SETTINGS_KEY_MAX];
      int btn;
      uint8_t *tbl;
      n = sscanf(k + 10, "%63[^.].%*s", name);
      dot = strrchr(k + 10, '.');
      if (n == 1 && dot) {
        btn = tod_pad_button_from_name(name);
        tbl = bind_target(in->pad_menu_act, in->pad_game_act, dot + 1);
        if (btn >= 0 && tbl)
          bind_column(tbl, TOD_PAD_BUTTONS, (size_t)btn, v);
      }
    } else if (strncmp(k, "input.mouse.", 12) == 0) {
      char name[TOD_SETTINGS_KEY_MAX];
      int idx = -1;
      uint8_t *tbl;
      n = sscanf(k + 12, "%63[^.].%*s", name);
      dot = strrchr(k + 12, '.');
      if (n == 1 && dot) {
        if (strcmp(name, "left") == 0)
          idx = 0;
        else if (strcmp(name, "middle") == 0)
          idx = 1;
        else if (strcmp(name, "right") == 0)
          idx = 2;
        tbl = bind_target(in->mouse_menu_act, in->mouse_game_act, dot + 1);
        if (idx >= 0 && tbl)
          bind_column(tbl, 3, (size_t)idx, v);
      }
    }
  }
  /* held dpad directions may belong to actions that just got rebound away
   * from move — drop exactly those; unchanged bindings keep their holds
   * (held refs release correctly through their acquired-action slots) */
  {
    int b, p;

    for (b = 11; b < TOD_PAD_BUTTONS; b++)
      if (in->pad_game_act[b] != TOD_ACT_GAME_MOVE)
        for (p = 0; p < TOD_PADS; p++)
          in->pad_dp_held[p][b - 11] = 0;
  }
  /* derived state follows the new bindings/deadzone immediately instead of
   * lingering until the next device event (movement is gameplay state) */
  if (in->context == TOD_CTX_GAMEPLAY) {
    recompute_mkb_move(in);
    for (i = 0; i < TOD_PADS; i++)
      recompute_pad_move(in, i);
  }
}

void tod_input_load_bindings(tod_input *in, const tod_settings *s)
{
  load_bindings(in, s);
}
