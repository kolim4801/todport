/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef TOD_SIM_MOD_OVERLAY_H
#define TOD_SIM_MOD_OVERLAY_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef enum tod_difficulty {
    TOD_DIFF_BASE = 0,
    TOD_DIFF_EASY = 1,
    TOD_DIFF_MEDIUM = 2,
    TOD_DIFF_HARD = 3
} tod_difficulty;

bool tod_difficulty_parse(const char *s, tod_difficulty *out);
const char *tod_difficulty_name(tod_difficulty diff);
const char *tod_difficulty_tier_dir(tod_difficulty diff);
const char *tod_difficulty_expected_sha256(tod_difficulty diff);

/* The flat path is tried only when hashing the tier path fails. */
int tod_mod_overlay_resolve_and_verify(const char *mod_dir, tod_difficulty diff,
                                       char *out_lot_path, size_t out_cap,
                                       uint8_t out_sha256[32]);

#endif
