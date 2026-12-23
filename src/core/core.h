/* SPDX-License-Identifier: GPL-3.0-or-later */
/* todport core: tick scheduling, deterministic math/RNG, canonical encoding
 * (ARCHITECTURE.md). L0-2: engine identity + component registry + the pure
 * fixed-tick accumulator. Device clocks stay in platform — core primitives
 * receive injected elapsed time, never sample a clock themselves. */
#ifndef TOD_CORE_H
#define TOD_CORE_H

#include <stddef.h>
#include <stdint.h>

#define TOD_VERSION "0.2.1" /* keep in sync with project() in CMakeLists.txt */

/* Provisional bootstrap rate (D-005): 30 ticks/s until RE evidence (P-01)
 * locks the original quantisation — tracked as OPEN-018 in MASTER-PLAN §9. */
#define TOD_TICK_HZ_PROVISIONAL 30u

/* Engine version string ("major.minor.patch"). */
const char *tod_version(void);

/* Component ids exactly as named in ARCHITECTURE.md, NULL-terminated. */
const char *const *tod_components(void);

/* Registry size (number of src/ components; 10 at L0-1). */
size_t tod_component_count(void);

/* Component id as listed in ARCHITECTURE.md / tod_components(). */
const char *tod_core_component(void);

/* Fixed-tick accumulator (pure, deterministic, no clock access).
 * The platform layer measures frame time and injects it via
 * tod_tickclock_advance(); identical input sequences emit identical tick
 * sequences on every architecture (project rule 6, D-005). */
typedef struct {
  uint64_t dt_ns;          /* fixed tick period in nanoseconds */
  uint64_t accumulator_ns; /* sub-tick remainder carried between frames */
  uint32_t max_catchup;    /* death-spiral clamp: ticks per advance */
  uint64_t total_ticks;    /* ticks emitted since init */
} tod_tickclock;

/* Configure for tick_hz ticks/s with the catch-up clamp. A stalled frame
 * may emit at most max_catchup ticks; debt beyond the clamp is discarded so
 * a slow frame never spirals into a growing backlog. tick_hz 0 disables the
 * clock (advance is a no-op); a NULL clock is rejected. */
void tod_tickclock_init(tod_tickclock *tc, uint32_t tick_hz,
                        uint32_t max_catchup);

/* Add frame_ns of elapsed time; returns the ticks now due (0..max_catchup).
 * Oversized frames (clock jump, debugger pause) are capped at the clamp. */
uint32_t tod_tickclock_advance(tod_tickclock *tc, uint64_t frame_ns);

/* --- Replay hashing (L0-5, D-005) --------------------------------------- */
/* Streaming FNV-1a/64 over canonical encodings. The hasher exists so sims
 * fold state incrementally instead of serialising buffers; integers are
 * fed little-endian (via the typed helpers) so digests are byte-identical
 * on every architecture — the replay gate compares raw u64 digests only. */
typedef struct {
  uint64_t h; /* running FNV-1a/64 state */
} tod_hasher;

void tod_hasher_init(tod_hasher *h);
void tod_hasher_bytes(tod_hasher *h, const void *data, size_t len);
void tod_hasher_u8(tod_hasher *h, uint8_t v);
void tod_hasher_u32(tod_hasher *h, uint32_t v);
void tod_hasher_u64(tod_hasher *h, uint64_t v);
uint64_t tod_hasher_digest(const tod_hasher *h);

/* One-shot FNV-1a/64 over raw bytes (was the L0-3 render-gate helper;
 * canonical home is core since L0-5). */
uint64_t tod_fnv1a64(const void *data, size_t len);

/* --- Deterministic sim RNG (L0-5, D-005) -------------------------------- */
/* xoshiro256** seeded by SplitMix64 — same construction as the realmrun
 * family RNG: pure wrapping uint64_t arithmetic and rotations only, no
 * floating point, no hidden globals, so a seed yields the identical stream
 * on x86_64 and arm64 (golden-vector gated). Separate concerns get separate
 * tod_rng instances (explicit streams, D-005) — never share one generator
 * across subsystems. */
#define TOD_RNG_STATE_WORDS 4

typedef struct {
  uint64_t s[TOD_RNG_STATE_WORDS];
} tod_rng;

/* Seed from a 64-bit value; every seed (including 0) yields a full-period
 * stream (SplitMix64 guarantees a non-zero xoshiro state). */
void tod_rng_seed(tod_rng *rng, uint64_t seed);

/* Raw 64-bit output; advances the state one step. */
uint64_t tod_rng_next_u64(tod_rng *rng);

/* Uniform integer in [0, bound) free of modulo bias (rejection sampling).
 * bound 0 is degenerate: returns 0 WITHOUT drawing — mirroring the family
 * percent(0/100) short-circuit so stream position stays predictable. */
uint64_t tod_rng_uniform_u64(tod_rng *rng, uint64_t bound);

/* Portable save/restore of the full state — replay checkpoints resume the
 * exact stream (the four words are the wire form, endian-explicit). */
void tod_rng_save(const tod_rng *rng, uint64_t out[TOD_RNG_STATE_WORDS]);
void tod_rng_restore(tod_rng *rng, const uint64_t in[TOD_RNG_STATE_WORDS]);

#endif
