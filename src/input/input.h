/* SPDX-License-Identifier: GPL-3.0-or-later */
/* input: device bindings, player slots and command construction
 * (ARCHITECTURE.md). L0-4: mouse+KB reference path (seat 0), data-driven
 * controller bindings with hotplug + seat adoption, menu-only touch
 * (D-003a — gameplay touch is rejected and counted, B-010) and the 4-seat
 * device registry as couch-coop groundwork. No SDL types here: events
 * arrive in the neutral platform form. */
#ifndef TOD_INPUT_H
#define TOD_INPUT_H

#include <stddef.h>
#include <stdint.h>

#include "platform/platform.h"

/* Component id as listed in ARCHITECTURE.md / tod_components(). */
const char *tod_input_component(void);

/* --- Seats --------------------------------------------------------------- */
/* Four human seats on one shared screen (D-003d). Seat 0 is permanently the
 * mouse+keyboard reference seat (D-003c); pads adopt seats 1..3. */
#define TOD_SEATS 4
#define TOD_SEAT_MKB 0
#define TOD_SEAT_NONE (-1) /* pad without a seat */

/* Pads present can exceed seats — adoption is seat-limited, presence is not. */
#define TOD_PADS 8

/* --- Actions -------------------------------------------------------------- */
/* Abstract actions the L0 plumbing routes. The concrete original mechanics
 * (click-to-move details, hero commands) attach after RE; HERO_* are the
 * reserved party-select edges. */
typedef enum {
  TOD_ACT_NONE = 0,
  /* menu column */
  TOD_ACT_MENU_UP = 1,
  TOD_ACT_MENU_DOWN,
  TOD_ACT_MENU_LEFT,
  TOD_ACT_MENU_RIGHT,
  TOD_ACT_MENU_CONFIRM,
  TOD_ACT_MENU_CANCEL,
  /* shared */
  TOD_ACT_PAUSE,
  TOD_ACT_HERO_1,
  TOD_ACT_HERO_2,
  TOD_ACT_HERO_3,
  TOD_ACT_HERO_4,
  /* gameplay column */
  TOD_ACT_GAME_MOVE,      /* held: direction vector in tod_cmd */
  TOD_ACT_GAME_PRIMARY,   /* main click / attack */
  TOD_ACT_GAME_SECONDARY, /* alternate / context action */
  TOD_ACT_COUNT
} tod_action;

const char *tod_action_name(tod_action a); /* "menu_up".."secondary" */
tod_action tod_action_from_name(const char *name);

/* --- Contexts (D-003a touch boundary) ------------------------------------- */
typedef enum {
  TOD_CTX_GAMEPLAY = 0, /* touch rejected here */
  TOD_CTX_MENU,         /* the only context touch acts in */
} tod_input_context;

/* --- Per-seat command snapshot -------------------------------------------- */
/* Deterministic by construction: pure function of the event stream since
 * init; consumed tick-stamped from L0-5 on. */
typedef struct {
  uint32_t buttons; /* held TOD_ACT bits (gameplay column) */
  uint32_t pressed; /* TOD_ACT edges since the last tod_input_new_frame */
  float move_x, move_y;  /* analog vector, deadzone applied, [-1,1] */
  float pointer_x, pointer_y; /* pixels; MKB: real mouse, menu touch: finger */
  uint32_t pointer_buttons;   /* 1 left / 2 middle / 4 right held */
} tod_cmd;

typedef struct {
  int present;    /* device seen, not necessarily owning a seat */
  int seat;       /* TOD_SEAT_NONE or 0..TOD_SEATS-1 */
  uint32_t id;    /* neutral instance id from TOD_EV_PAD_ADDED */
  char name[24];
} tod_pad_info;

typedef struct tod_input {
  tod_input_context context;
  bool focused;
  int8_t pad_event;
  char pad_event_name[64];
  int viewport_w, viewport_h; /* touch normalised -> pixel mapping */

  /* seat 0 (mouse+KB reference, D-003c) */
  uint8_t key_held[TOD_KEY_COUNT];
  uint8_t key_pressed[TOD_KEY_COUNT];
  float mouse_x, mouse_y;
  uint32_t mouse_buttons; /* SDL mask: 1 left / 2 middle / 4 right */
  int32_t wheel_y;
  uint32_t mouse_pressed;
  tod_cmd mkb;
  uint8_t mkb_hold[TOD_ACT_COUNT]; /* gameplay hold refs per action */
  uint8_t key_hold_act[TOD_KEY_COUNT]; /* action each key acquired */
  uint8_t mouse_hold_act[3]; /* action each mouse button acquired */

  /* pad seats */
  tod_cmd pad_cmd[TOD_PADS];
  tod_pad_info pads[TOD_PADS];
  uint8_t pad_dp_held[TOD_PADS][4]; /* dpup/dpdown/dpleft/dpright held */
  float pad_axis_x[TOD_PADS], pad_axis_y[TOD_PADS]; /* raw left stick */
  uint8_t pad_hold[TOD_PADS][TOD_ACT_COUNT]; /* gameplay hold refs */
  uint8_t pad_btn_hold_act[TOD_PADS][TOD_PAD_BUTTONS]; /* acquired actions */

  /* data-driven bindings (defaults compiled in, INI-overridable) */
  uint8_t key_menu_act[TOD_KEY_COUNT];
  uint8_t key_game_act[TOD_KEY_COUNT];
  uint8_t mouse_menu_act[3]; /* index 0 left / 1 middle / 2 right */
  uint8_t mouse_game_act[3];
  uint8_t pad_menu_act[TOD_PAD_BUTTONS];
  uint8_t pad_game_act[TOD_PAD_BUTTONS];
  float deadzone; /* 0..1 of full axis range */

  /* touch state (menu context only; first finger wins, others ignored) */
  int touch_active;
  int64_t touch_device, touch_finger; /* full-width SDL touch ids */
  float touch_start_fx, touch_start_fy;
  float touch_last_fx, touch_last_fy; /* previous motion sample */
  float touch_travel; /* cumulative gesture distance: taps stay near zero */
  uint32_t touch_rejected; /* gameplay-context touch events dropped (gate) */
} tod_input;

void tod_input_init(tod_input *in); /* defaults, no devices bound yet */
void tod_input_set_viewport(tod_input *in, int w, int h);
void tod_input_set_context(tod_input *in, tod_input_context ctx);

/* Feeds one neutral event; returns 1 when it changed input state. Pure
 * bookkeeping, no callbacks — tests drive this directly. */
int tod_input_handle_event(tod_input *in, const tod_event *ev);

/* Drains the platform event ring through tod_input_handle_event. */
void tod_input_pump(tod_input *in);
int32_t tod_input_take_wheel(tod_input *in);

/* Command snapshot per seat (NULL when the seat is free). Seat 0 is always
 * the mouse+KB reference. */
const tod_cmd *tod_input_cmd(const tod_input *in, int seat);

/* Clears the per-frame edge masks (pressed) after the consumer read them. */
void tod_input_new_frame(tod_input *in);

/* --- Seat registry (couch-coop groundwork) -------------------------------- */
/* Seat TOD_SEAT_MKB returns 0. Other seats return a zero-based pad index or -1. */
int tod_input_seat_owner(const tod_input *in, int seat);
/* Explicit session reassignment (ARCHITECTURE.md: reconnected pads never
 * steal seats automatically). Frees the pad's previous seat. 0 on success. */
int tod_input_assign_seat(tod_input *in, int seat, uint32_t pad_id);
const tod_pad_info *tod_input_pad(const tod_input *in, uint32_t pad_id);

/* --- Data-driven bindings ---------------------------------------------------
 * INI keys (settings store, L0-2 reader):
 *   input.key.<keyname>.menu / .game  = <action>
 *   input.pad.<buttonname>.menu / .game = <action>
 *   input.mouse.<left|middle|right>.menu / .game = <action>
 *   input.pad.deadzone = 0.25
 * Unknown names/actions are skipped with a warning; "none" unbinds. */
void tod_input_load_bindings(tod_input *in, const tod_settings *s);

#endif
