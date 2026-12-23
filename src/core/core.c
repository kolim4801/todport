/* SPDX-License-Identifier: GPL-3.0-or-later */
/* todport core (L0-2): engine identity + component registry + the pure
 * fixed-tick accumulator. L0-5 adds replay hashing (streaming FNV-1a/64)
 * and the deterministic sim RNG (xoshiro256** seeded by SplitMix64). */
#include "core/core.h"

/* Canonical component order — must mirror TOD_COMPONENTS in CMakeLists.txt
 * and the module-contract table in ARCHITECTURE.md (guarded by
 * tests/test_components.c). No net component: multiplayer is local couch
 * only (project rule 3). */
static const char *const g_components[] = {
  "core", "platform", "vfs", "fmt", "sim", "ai",
  "input", "ui", "render", "audio", NULL,
};

const char *tod_version(void)
{
  return TOD_VERSION;
}

const char *const *tod_components(void)
{
  return g_components;
}

size_t tod_component_count(void)
{
  size_t n = 0;
  while (g_components[n])
    n++;
  return n;
}

const char *tod_core_component(void)
{
  return "core";
}

void tod_tickclock_init(tod_tickclock *tc, uint32_t tick_hz,
                        uint32_t max_catchup)
{
  if (!tc)
    return;
  tc->accumulator_ns = 0;
  tc->total_ticks = 0;
  tc->max_catchup = max_catchup ? max_catchup : 1u;
  if (tick_hz == 0) { /* disabled clock: advance stays a no-op */
    tc->dt_ns = 0;
    return;
  }
  /* rounded fixed period: 1e9/30 -> 33333333 ns (sub-ns residue is carried
   * by the accumulator; the final rate is an RE question, OPEN-018) */
  tc->dt_ns = (1000000000ULL + tick_hz / 2u) / tick_hz;
  tc->accumulator_ns = 0;
  tc->max_catchup = max_catchup ? max_catchup : 1u;
  tc->total_ticks = 0;
}

uint32_t tod_tickclock_advance(tod_tickclock *tc, uint64_t frame_ns)
{
  uint32_t due = 0;
  uint64_t cap;

  if (!tc || tc->dt_ns == 0)
    return 0;
  cap = (uint64_t)tc->max_catchup * tc->dt_ns;
  if (frame_ns > cap)
    frame_ns = cap; /* debugger pause / clock jump: never repay lost time */
  tc->accumulator_ns += frame_ns;
  while (due < tc->max_catchup && tc->accumulator_ns >= tc->dt_ns) {
    tc->accumulator_ns -= tc->dt_ns;
    due++;
  }
  if (tc->accumulator_ns >= tc->dt_ns)
    tc->accumulator_ns = 0; /* clamp reached: discard the remaining debt */
  tc->total_ticks += due;
  return due;
}

/* --- Replay hashing (L0-5) ---------------------------------------------- */

#define TOD_FNV1A64_BASIS 0xcbf29ce484222325ull
#define TOD_FNV1A64_PRIME 0x100000001b3ull

void tod_hasher_init(tod_hasher *h)
{
  h->h = TOD_FNV1A64_BASIS;
}

void tod_hasher_bytes(tod_hasher *h, const void *data, size_t len)
{
  const uint8_t *p = data;
  size_t i;

  for (i = 0; i < len; i++) {
    h->h ^= p[i];
    h->h *= TOD_FNV1A64_PRIME;
  }
}

void tod_hasher_u8(tod_hasher *h, uint8_t v)
{
  h->h ^= v;
  h->h *= TOD_FNV1A64_PRIME;
}

void tod_hasher_u32(tod_hasher *h, uint32_t v)
{
  tod_hasher_u8(h, (uint8_t)(v & 0xffu));
  tod_hasher_u8(h, (uint8_t)((v >> 8) & 0xffu));
  tod_hasher_u8(h, (uint8_t)((v >> 16) & 0xffu));
  tod_hasher_u8(h, (uint8_t)((v >> 24) & 0xffu));
}

void tod_hasher_u64(tod_hasher *h, uint64_t v)
{
  tod_hasher_u32(h, (uint32_t)(v & 0xffffffffu));
  tod_hasher_u32(h, (uint32_t)(v >> 32));
}

uint64_t tod_hasher_digest(const tod_hasher *h)
{
  return h->h;
}

uint64_t tod_fnv1a64(const void *data, size_t len)
{
  tod_hasher h;

  tod_hasher_init(&h);
  tod_hasher_bytes(&h, data, len);
  return tod_hasher_digest(&h);
}

/* --- Deterministic sim RNG (L0-5) --------------------------------------- */

static uint64_t tod_rotl64(uint64_t x, unsigned k)
{
  return (x << k) | (x >> (64u - k));
}

static uint64_t tod_splitmix64_next(uint64_t *x)
{
  uint64_t z = (*x += 0x9e3779b97f4a7c15ull);

  z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ull;
  z = (z ^ (z >> 27)) * 0x94d049bb133111ebull;
  return z ^ (z >> 31);
}

void tod_rng_seed(tod_rng *rng, uint64_t seed)
{
  uint64_t sm = seed;
  int i;

  for (i = 0; i < TOD_RNG_STATE_WORDS; i++)
    rng->s[i] = tod_splitmix64_next(&sm);
}

uint64_t tod_rng_next_u64(tod_rng *rng)
{
  uint64_t result = tod_rotl64(rng->s[1] * 5u, 7) * 9u;
  uint64_t t = rng->s[1] << 17;

  rng->s[2] ^= rng->s[0];
  rng->s[3] ^= rng->s[1];
  rng->s[1] ^= rng->s[2];
  rng->s[0] ^= rng->s[3];
  rng->s[2] ^= t;
  rng->s[3] = tod_rotl64(rng->s[3], 45);
  return result;
}

uint64_t tod_rng_uniform_u64(tod_rng *rng, uint64_t bound)
{
  uint64_t lo, hi, x;

  if (bound < 2u)
    return 0; /* degenerate [0, bound): no draw, stream position preserved */

  /* modulo with rejection (arc4random_uniform pattern): x = m + r with
   * m the greatest multiple of bound <= x; if m + bound would wrap past
   * UINT64_MAX the tail interval is short, biased — reject and re-draw */
  x = tod_rng_next_u64(rng);
  lo = x % bound;
  hi = x - lo;
  while (hi > UINT64_MAX - bound) {
    x = tod_rng_next_u64(rng);
    lo = x % bound;
    hi = x - lo;
  }
  return lo;
}

void tod_rng_save(const tod_rng *rng, uint64_t out[TOD_RNG_STATE_WORDS])
{
  int i;

  for (i = 0; i < TOD_RNG_STATE_WORDS; i++)
    out[i] = rng->s[i];
}

void tod_rng_restore(tod_rng *rng, const uint64_t in[TOD_RNG_STATE_WORDS])
{
  int i;

  for (i = 0; i < TOD_RNG_STATE_WORDS; i++)
    rng->s[i] = in[i];
}
