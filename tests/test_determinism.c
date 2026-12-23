/* SPDX-License-Identifier: GPL-3.0-or-later */
/* test_determinism -- L0-5 gate: FNV-1a/64 hashing (golden vectors +
 * incremental==one-shot), xoshiro256** SplitMix64-seeded RNG (golden streams,
 * unbiased uniform, degenerate no-draw, save/restore resume), and the sim
 * replay contract: same seed + same script inputs => identical digest,
 * different seed => different digest, mid-run checkpoint resume exact.
 * Goldens are architecture-independent by construction — the same values
 * must appear under aarch64 qemu and on the VIM1S board (L0-7 MATCH). */
#include <stdio.h>
#include <string.h>

#include "core/core.h"
#include "sim/sim.h"

#define CHECK(cond) do { \
    if (!(cond)) { \
      fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
      return 1; \
    } \
  } while (0)

static uint64_t run_replay(uint64_t seed, long ticks, tod_sim_state *out)
{
  tod_sim_script sc;
  tod_sim_input in;
  long i;

  tod_sim_init(out, seed);
  tod_sim_script_init(&sc, seed);
  for (i = 0; i < ticks; i++) {
    tod_sim_script_next(&sc, &in);
    tod_sim_tick(out, &in);
  }
  return tod_sim_digest(out);
}

int main(void)
{
  /* --- FNV-1a/64: published reference vectors -------------------------- */
  CHECK(tod_fnv1a64("", 0) == 0xcbf29ce484222325ull);
  CHECK(tod_fnv1a64("a", 1) == 0xaf63dc4c8601ec8cull);
  CHECK(tod_fnv1a64("foobar", 6) == 0x85944171f73967e8ull);

  { /* incremental hashing == one-shot over the same bytes */
    tod_hasher h;
    tod_hasher_init(&h);
    tod_hasher_bytes(&h, "foo", 3);
    tod_hasher_bytes(&h, "bar", 3);
    CHECK(tod_hasher_digest(&h) == tod_fnv1a64("foobar", 6));
  }

  { /* typed helpers: little-endian canonical encoding */
    tod_hasher a, b;
    uint8_t le8[8] = {0xef, 0xcd, 0xab, 0x89, 0x67, 0x45, 0x23, 0x01};
    tod_hasher_init(&a);
    tod_hasher_init(&b);
    tod_hasher_u64(&a, 0x0123456789abcdefull);
    tod_hasher_bytes(&b, le8, sizeof le8);
    CHECK(tod_hasher_digest(&a) == tod_hasher_digest(&b));
  }

  /* --- RNG: golden streams (xoshiro256** via SplitMix64 seed) ---------- */
  {
    static const uint64_t want1[4] = {0xb3f2af6d0fc710c5ull,
                                      0x853b559647364ceaull,
                                      0x92f89756082a4514ull,
                                      0x642e1c7bc266a3a7ull};
    static const uint64_t want0[4] = {0x99ec5f36cb75f2b4ull,
                                      0xbf6e1f784956452aull,
                                      0x1a5f849d4933e6e0ull,
                                      0x6aa594f1262d2d2cull};
    tod_rng r;
    int i;

    tod_rng_seed(&r, 1);
    for (i = 0; i < 4; i++)
      CHECK(tod_rng_next_u64(&r) == want1[i]);
    tod_rng_seed(&r, 0); /* seed 0 must be a valid full-period stream too */
    for (i = 0; i < 4; i++)
      CHECK(tod_rng_next_u64(&r) == want0[i]);
  }

  { /* unbiased uniform: golden sequence, stays inside [0, bound) */
    static const uint64_t want[8] = {1, 4, 2, 5, 5, 4, 2, 3};
    tod_rng r;
    int i;

    tod_rng_seed(&r, 1);
    for (i = 0; i < 8; i++) {
      uint64_t v = tod_rng_uniform_u64(&r, 6);
      CHECK(v == want[i]); /* and implicitly v < 6 */
    }
  }

  { /* degenerate bounds must not draw: stream position preserved */
    tod_rng a, b;
    uint64_t first;
    tod_rng_seed(&a, 7);
    tod_rng_seed(&b, 7);
    first = tod_rng_next_u64(&a);
    CHECK(tod_rng_uniform_u64(&b, 0) == 0);
    CHECK(tod_rng_uniform_u64(&b, 1) == 0);
    CHECK(tod_rng_next_u64(&b) == first); /* b never advanced past draw 1 */
  }

  { /* save/restore resumes the exact stream */
    tod_rng r, resumed;
    uint64_t wire[TOD_RNG_STATE_WORDS], after[3], resume[3];
    int i;

    tod_rng_seed(&r, 42);
    (void)tod_rng_next_u64(&r);
    (void)tod_rng_next_u64(&r);
    tod_rng_save(&r, wire);
    for (i = 0; i < 3; i++)
      after[i] = tod_rng_next_u64(&r);
    tod_rng_restore(&resumed, wire);
    for (i = 0; i < 3; i++)
      resume[i] = tod_rng_next_u64(&resumed);
    CHECK(memcmp(after, resume, sizeof after) == 0);
  }

  /* --- sim replay contract (the --replay gate, in-process) ------------- */
  {
    tod_sim_state a, b;
    uint64_t da = run_replay(1, 64, &a);
    uint64_t db = run_replay(1, 64, &b);

    CHECK(da == db);               /* same seed + inputs => identical digest */
    CHECK(da == 0xb2dfd1f48c10c061ull); /* golden digest, 64 ticks, seed 1 */
    CHECK(a.tick == 64 && b.tick == 64);
  }

  { /* different seed (=> different inputs + world stream) => divergence */
    tod_sim_state a, b;
    uint64_t da = run_replay(1, 64, &a);
    uint64_t db = run_replay(2, 64, &b);
    CHECK(da != db);
    CHECK(db == 0x11082c034f191c1eull); /* golden digest, 64 ticks, seed 2 */
  }

  { /* tick count matters: prefix runs are not confused with longer ones */
    tod_sim_state a, b;
    CHECK(run_replay(1, 32, &a) != run_replay(1, 64, &b));
  }

  { /* mid-run checkpoint: snapshot + replay the tail => same end digest */
    tod_sim_state run, snap, redo;
    tod_sim_script sc;
    tod_sim_input in;
    uint64_t full, tail;
    long i;

    tod_sim_init(&run, 9);
    tod_sim_script_init(&sc, 9);
    for (i = 0; i < 48; i++) {
      tod_sim_script_next(&sc, &in);
      tod_sim_tick(&run, &in);
    }
    snap = run; /* full POD copy incl. rng state = the checkpoint */
    for (i = 48; i < 96; i++) {
      tod_sim_script_next(&sc, &in);
      tod_sim_tick(&run, &in);
    }
    full = tod_sim_digest(&run);

    redo = snap; /* restore and re-drive the identical tail inputs */
    tod_sim_script_init(&sc, 9);
    for (i = 0; i < 48; i++)
      tod_sim_script_next(&sc, &in); /* skip to the same script position */
    for (i = 48; i < 96; i++) {
      tod_sim_script_next(&sc, &in);
      tod_sim_tick(&redo, &in);
    }
    tail = tod_sim_digest(&redo);
    CHECK(full == tail);
  }

  { /* script stream is domain-separated from the world stream */
    tod_rng world, script;
    tod_rng_seed(&world, 5);
    tod_rng_seed(&script, 5 ^ TOD_SIM_SCRIPT_SEED_XOR);
    CHECK(tod_rng_next_u64(&world) != tod_rng_next_u64(&script));
  }

  CHECK(strcmp(tod_sim_component(), "sim") == 0);
  printf("determinism: all gates passed\n");
  return 0;
}
