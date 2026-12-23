#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-or-later
# L0-7 board deploy + smoke + render gate on the live VIM1S (vim1s-console,
# Buildroot/musl). Run from the build host after tools/vim1s-build.sh:
#   tools/vim1s-board.sh          deploy + smoke + GL gate (kmsdrm then wayland)
# Deployed under /root/todport/{static,gl} — code only, no assets (rule 1).
set -uo pipefail

ROOT=$(cd "$(dirname "$0")/.." && pwd)
REMOTE=${VIM1S_HOST:-vim1s}
BINS="todport tests/test_components tests/test_platform tests/test_render tests/test_input tests/test_determinism tests/test_coop"
fail=0

echo "== deploy =="
for flavour in static gl; do
  dir=$ROOT/build-vim1s-$flavour
  tar cf - -C "$dir" $BINS | ssh "$REMOTE" "mkdir -p /root/todport/$flavour && tar xf - -C /root/todport/$flavour" \
    || { echo "DEPLOY FAILED ($flavour)"; exit 1; }
done

echo "== board smoke: static build (cross-arch digest MATCH) =="
# Digest goldens are cross-arch (x86_64 host = qemu = board); the two 64-tick
# values mirror the ctest regexes in tests/CMakeLists.txt, the 2000/seed-7
# digest is asserted host-side in docs/VIM1S.md §3. grep -qx asserts the FULL
# line — a wrong board digest fails the gate instead of just printing.
ssh "$REMOTE" '
  set -e
  cd /root/todport/static
  ./todport --ticks 30000
  ./todport --replay 64 --seed 1 | grep -qx "replay: 64 ticks seed=1 digest=0xb2dfd1f48c10c061"
  ./todport --replay 64 --seed 2 | grep -qx "replay: 64 ticks seed=2 digest=0x11082c034f191c1e"
  ./todport --replay 2000 --seed 7 | grep -qx "replay: 2000 ticks seed=7 digest=0x0e814b559b8cedcd"
  echo "board replay digests MATCH goldens (1, 2, 7)"
' || fail=1

echo "== GL build: full suite headless (dummy default) =="
ssh "$REMOTE" '
  cd /root/todport/gl
  rc=0
  for t in components platform input determinism coop render; do
    SDL_VIDEODRIVER=dummy ./tests/test_$t >/tmp/$t.log 2>&1 || { echo "FAIL $t"; rc=1; }
  done
  echo "headless suite rc=$rc"
  exit $rc
' || fail=1

echo "== render gate, real video driver: kmsdrm (binding GLES2 gate) =="
# Measured 2026-11-17: the vim1s-compositor does NOT hold DRM master on card1,
# SDL acquires it — the plain kmsdrm run is the gate and MUST pass; the
# REQUIRE_DRM_MASTER=0 variant is informational only.
ssh "$REMOTE" '
  cd /root/todport/gl
  SDL_VIDEODRIVER=kmsdrm ./tests/test_render >/tmp/render-kmsdrm.log 2>&1
  rc=$?
  echo "kmsdrm rc=$rc"
  grep -iE "presenter|driver|gles|opengles2|software|note:" /tmp/render-kmsdrm.log | head -8
  [ $rc -eq 0 ] || tail -4 /tmp/render-kmsdrm.log
  exit $rc
' || fail=1
ssh "$REMOTE" '
  cd /root/todport/gl
  SDL_KMSDRM_REQUIRE_DRM_MASTER=0 SDL_VIDEODRIVER=kmsdrm ./tests/test_render >/tmp/render-kmsdrm-nm.log 2>&1
  echo "kmsdrm-nomaster rc=$? (informational)"
'

echo "== render gate, wayland under the vim1s-compositor (binding since L0-8) =="
# The L0-7 weak-symbol stub made xkb_context_new return NULL and wayland init
# fail; the real static musl libxkbcommon (vim1s-build.sh phase 2b) must let
# the driver come up for real under the board compositor — binding gate, same
# bit-exact oracle re-targeted to whatever size the compositor maps.
ssh "$REMOTE" '
  cd /root/todport/gl
  XDG_RUNTIME_DIR=/run WAYLAND_DISPLAY=wayland-0 \
    SDL_VIDEODRIVER=wayland ./tests/test_render >/tmp/render-wayland.log 2>&1
  rc=$?
  echo "wayland rc=$rc"
  grep -iE "presenter|driver|gles|opengles2|software|note:" /tmp/render-wayland.log | head -8
  [ $rc -eq 0 ] || tail -6 /tmp/render-wayland.log
  exit $rc
' || fail=1

echo "== results =="
[ $fail -eq 0 ] && echo "BOARD GATE: PASS" || echo "BOARD GATE: FAIL"
exit $fail
