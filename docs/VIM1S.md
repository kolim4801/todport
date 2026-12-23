# VIM1S runbook (L0-7/L0-8) — cross-builds, qemu gate, board smoke, GL render gates

Minimum target: **Khadas VIM1S** (Amlogic S905Y4, 4× Cortex-A35, Mali-G31,
vim1s-console Buildroot/musl image, kernel 7.0.0). Live board reachable from
the build host via `ssh vim1s` / `board-cp`.
Family bring-up path mirrors isleforge `docs/VIM1S.md` §4.1.

## 1. Toolchains (host)

Everything lives outside the repo, driven by `tools/vim1s-build.sh` (stamped,
idempotent; logs in `$TOD_VIM1S_WORK/logs`):

| piece | environment variable | example |
|---|---|---|
| musl cross GCC 11.2 | `TOD_MUSL_TC` | `/path/to/aarch64-linux-musl-cross` (required) |
| static SDL2 2.30.11 (dummy video/audio + software renderer) | `TOD_SDL2_STATIC_PREFIX` | `/path/to/sysroot-musl` (required) |
| SDL2 2.30.11 source tarball | `TOD_SDL2_SRC` | `/path/to/SDL2-2.30.11.tar.gz` (required) |
| static libxkbcommon 1.7.0 (wayland keyboard/compose) | `TOD_XKBC_SRC` | `$TOD_VIM1S_WORK/dl/libxkbcommon-1.7.0.tar.gz` (auto-fetched) |
| work dir (board sysroot, GL SDL2 prefix, logs) | `TOD_VIM1S_WORK` | `/path/to/vim1s-work` (required) |

Two CMake toolchain files (in-repo, `cmake/`):

* **A — `toolchain-vim1s-static.cmake` → `build-vim1s-static/`**: fully
  `-static` musl binary against the minimal static SDL2. Runs anywhere —
  qemu user-mode on the host and on the board headless. No GL (by design).
* **B — `toolchain-vim1s-gl.cmake` → `build-vim1s-gl/`** ("Board-SDL2"):
  SDL2 rebuilt against the **board's own GL stack** — `libdrm.so.2`,
  `libgbm.so.1`, `libEGL.so.1`/`libGLESv2.so.2` (dlopen'd by SDL), pulled
  from the live board into `$WORK/sysroot-board`. kmsdrm + wayland video,
  GLES2 renderer. Dynamic musl link (`-Wl,--allow-shlib-undefined`: the
  sysroot carries only direct deps; libgbm's closure — expat, wayland,
  libffi — resolves via the board's own loader at runtime).

Build both + run the qemu gate:

```sh
tools/vim1s-build.sh build     # sysroot pull, SDL2-GL, both cmake trees
tools/vim1s-build.sh all       # + cross-ctest in the VIM1S-class cgroup
```

### Build notes (what bit us — keep these flags)

* pkg-config module name is **`libdrm`** (not `drm`); the hand-written board
  `.pc` set must carry real versions (`libdrm ≥ 2.4.x`, `wayland-client
  ≥ 1.18`, `gbm ≥ 11`) or configure silently drops the backends.
* Debian ships `xf86drm.h`/`xf86drmMode.h` **top-level**, not under
  `libdrm/` — both are copied into `sysroot-board/usr/include/libdrm/` and
  passed via `CFLAGS` (SDL's generated Makefile ignores `KMSDRM_CFLAGS`).
* SDL 2.30 kmsdrm dlopens `libdrm.so.2`/`libgbm.so.1` (config header shows
  `SDL_VIDEO_DRIVER_KMSDRM_DYNAMIC`).
* **musl libxkbcommon build (L0-8, replaces the L0-7 stub):** SDL 2.30 calls
  libxkbcommon directly for wayland keyboard init/text input/dead-key compose.
  Upstream builds only with meson/python — forbidden by the family no-Python
  rule — so `vim1s-build.sh` phase 2b hand-compiles the committed 1.7.0
  sources with the musl cross gcc: everything ships in the release tarball
  except the bison parser, generated with `-p _xkbcommon_` (the prefix meson
  uses; without it the parser looks for `yylex` instead of the committed
  scanner's `_xkbcommon_lex` and the link fails). `config.h` mirrors meson's
  defaults for musl; the public headers are the same 1.7.0 the Debian dev
  package already put in the board sysroot. The `.a` drops in where the stub
  lived, so the GL toolchain's existing `-lxkbcommon` picks it up — real
  `xkb_context_new`, real compose, the wayland driver inits on the board.

## 2. Cross-ctest in the VIM1S-class cgroup (qemu)

`CMAKE_CROSSCOMPILING_EMULATOR=/usr/bin/qemu-aarch64` prefixes every test
binary; the run wraps `ctest` in a systemd scope modelling the board class:

```
systemd-run --scope -p CPUQuota=400% -p MemoryMax=1800M ctest \
  --test-dir build-vim1s-static --output-on-failure
```

Status (2026-11-17): **12/12 pass**, including the two replay golden-digest
regexes (`seed=1 → 0xb2dfd1f48c10c061`, `seed=2 → 0x11082c034f191c1e`) —
i.e. the aarch64 digests match the x86_64 goldens cross-arch.

## 3. Board smoke — `--ticks` / `--replay` MATCH

`tools/vim1s-board.sh` deploys both flavours to `/root/todport/{static,gl}`
(code only, no assets) and runs, on the live board:

| check | result (2026-11-17) |
|---|---|
| `--ticks 30000` | `headless: 30000 ticks @ 30 Hz`, wall < 1 s |
| `--replay 64 --seed 1` | `digest=0xb2dfd1f48c10c061` — **MATCH** (host, qemu, board) |
| `--replay 64 --seed 2` | `digest=0x11082c034f191c1e` — **MATCH** |
| `--replay 2000 --seed 7` | `digest=0x0e814b559b8cedcd` — **MATCH** (host + board) |
| GL build headless suite (dummy driver) | 6/6 pass on board |

## 4. Render gate with a real video driver (GLES2 bit-exact)

`test_render` defaults to `SDL_VIDEODRIVER=dummy` and **respects a caller
override** (L0-3 design). Under a real driver without windowed modes (kmsdrm
clamps the GBM surface to the desktop mode, here 800x600) the gate
re-targets pattern + oracle to the presenter's actual output — pattern and
oracle are pure functions of the size; under `dummy` the strict
`output == requested` check stays.

```sh
ssh vim1s 'cd /root/todport/gl && SDL_VIDEODRIVER=kmsdrm ./tests/test_render'
```

Status (2026-11-17, live board, HDMI connected):

* **`SDL_VIDEODRIVER=kmsdrm` → PASS** — presenter `opengles2` (AUTO) **and**
  forced `software`, both **bit-exact** vs the pure-C oracle at 800x600 on
  the Mali-G31 — the first real-GPU validation of the L0-3 AUTO path.
* `SDL_KMSDRM_REQUIRE_DRM_MASTER=0` variant also PASSes (the vim1s-compositor
  does not block DRM master on card1 here).
* **`SDL_VIDEODRIVER=wayland` → PASS (L0-8)** under the vim1s-compositor
  (`/run/wayland-0`): presenter `opengles2` (AUTO) **and** forced `software`,
  both **bit-exact** at 1024x768. The compositor maps every window at its own
  fixed output size, so the size-pure gate re-targets (same mechanism as the
  kmsdrm clamp); the gate buffers now carry Full HD headroom. Binding gate in
  `tools/vim1s-board.sh` since L0-8.

## 5. Budget baseline (L0-9, done) & follow-ups

* **VIM1S budget baseline — measured 2026-11-17** on the live board with
  `tools/vim1s-bench.c` (static musl harness: fork→reap wall time on
  CLOCK_MONOTONIC + peak RSS as the max of exec-gated 200 µs VmHWM sampling
  and `wait4()` `ru_maxrss` — on this kernel each mechanism has a blind spot
  the other covers, see the tool header; build with the musl cross gcc,
  deploy next to the stripped targets under `/root/todport/size`). Numbers
  and §7 acceptance comparison live in **MASTER-PLAN §7.1** — peak RSS
  ≤30.3 MiB (wayland render gate), shell launch 1.26 / 5.67 ms, stripped
  binaries 1.57–1.74 MiB, all render gates rc=0 during the runs.
  Measurement gotcha for future baselines: `--ticks N` with no observable
  output dead-code-eliminates the tick loop (200M “ticks” still exit in
  ~1.5 ms) — hold the shell alive with `--replay N` (digest output forces
  real ticks).
* Next: L1 format slices (see CHECKLIST.md); remeasure the §7.1 baseline
  per protocol whenever a perf-relevant slice merges.
