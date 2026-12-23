#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-or-later
# L0-7 VIM1S cross-build driver (host side, the build host). Two toolchains:
#   static  toolchain-vim1s-static.cmake -> build-vim1s-static/  (qemu + board smoke)
#   gl      toolchain-vim1s-gl.cmake     -> build-vim1s-gl/      (board render gate)
# Work dir TOD_VIM1S_WORK holds the pulled board sysroot and the Board-SDL2 build.
# Phases are stamped; re-running skips finished phases. Logs: $WORK/logs/.
set -euo pipefail

ROOT=$(cd "$(dirname "$0")/.." && pwd)
WORK=${TOD_VIM1S_WORK:?Set TOD_VIM1S_WORK to the work directory}
TC=${TOD_MUSL_TC:?Set TOD_MUSL_TC to the musl cross toolchain root}
SDL2_STATIC_PREFIX=${TOD_SDL2_STATIC_PREFIX:?Set TOD_SDL2_STATIC_PREFIX to the static SDL2 prefix}
SDL2_SRC=${TOD_SDL2_SRC:?Set TOD_SDL2_SRC to the SDL2 source tarball}
XKBC_VER=1.7.0
XKBC_SRC=${TOD_XKBC_SRC:-}   # optional: pre-downloaded libxkbcommon tarball
REMOTE=${VIM1S_HOST:-vim1s}
SYSB=$WORK/sysroot-board
PREFIX_GL=$WORK/prefix-gl
LOGS=$WORK/logs

die() { echo "[vim1s-build] ERROR: $*" >&2; exit 1; }
log() { echo "[vim1s-build] $*"; }

# Root-run script: env-supplied paths are only trusted as absolute,
# traversal-free locations, so log redirections, mkdir -p and installs cannot
# be steered at arbitrary files (review finding, pre-commit 2026-11-17).
XKBC_TARBALL=${XKBC_SRC:-$WORK/dl/libxkbcommon-$XKBC_VER.tar.gz}
for v in WORK TC SDL2_STATIC_PREFIX SDL2_SRC XKBC_TARBALL; do
  eval "p=\$$v"
  case "$p" in
    /*) ;;
    *) die "\$TOD_${v#TOD_} must be an absolute path: $p" ;;
  esac
  case "$p" in *..*|*" "*|*$'\t'*) die "path with '..' or whitespace rejected: $p" ;; esac
done

mkdir -p "$SYSB/usr/lib" "$SYSB/usr/include" "$PREFIX_GL" "$LOGS"

# --- phase 1: board GL sysroot (libs from the live board, headers from host) --
if [ ! -e "$SYSB/usr/lib/libgbm.so.1" ]; then
  log "pulling board GL libraries from $REMOTE"
  ssh "$REMOTE" "cd /usr/lib && tar cf - libdrm.so* libgbm.so* libEGL.so* libGLESv2.so* libGLESv1_CM.so* libexpat.so* libwayland-client.so* libwayland-cursor.so* libwayland-egl.so* 2>/dev/null" \
    | tar xf - -C "$SYSB/usr/lib"
  # dev symlinks in case the board image ships only SONAMEs
  ( cd "$SYSB/usr/lib"
    [ -e libdrm.so ]   || ln -s libdrm.so.2 libdrm.so
    [ -e libgbm.so ]   || ln -s libgbm.so.1 libgbm.so
    [ -e libEGL.so ]   || ln -s libEGL.so.1 libEGL.so
    [ -e libGLESv2.so ] || ln -s libGLESv2.so.2 libGLESv2.so )
fi
if [ ! -e "$SYSB/usr/include/gbm.h" ]; then
  log "copying arch-independent GL headers from the host"
  dpkg -s libdrm-dev libgbm-dev libwayland-dev libxkbcommon-dev >/dev/null 2>&1 || \
    apt-get install -y --no-install-recommends libdrm-dev libgbm-dev \
      libwayland-dev libxkbcommon-dev
  mkdir -p "$SYSB/usr/include/libdrm"
  cp /usr/include/libdrm/*.h "$SYSB/usr/include/libdrm/"
  # Debian keeps the core libdrm headers top-level, not under libdrm/
  cp /usr/include/xf86drm*.h "$SYSB/usr/include/libdrm/" 2>/dev/null || true
  cp /usr/include/gbm.h "$SYSB/usr/include/"
  for d in EGL GLES2 GLES3 KHR; do
    [ -d "/usr/include/$d" ] && cp -r "/usr/include/$d" "$SYSB/usr/include/"
  done
  cp /usr/include/wayland-*.h "$SYSB/usr/include/" 2>/dev/null || true
  [ -d /usr/include/xkbcommon ] && cp -r /usr/include/xkbcommon "$SYSB/usr/include/"
  # minimal .pc set: link -ldrm/-lgbm from the board sysroot; EGL/GLES2 and the
  # wayland client stack are dlopen'd by SDL 2.30 (empty Libs).
  mkdir -p "$SYSB/usr/lib/pkgconfig"
  for spec in \
    "libdrm|libdrm|2.4.124|Cflags: -I\${pcfiledir}/../../include/libdrm|Libs: -L\${pcfiledir}/.. -ldrm" \
    "gbm|gbm|21.1.0|Cflags: -I\${pcfiledir}/../../include|Libs: -L\${pcfiledir}/.. -lgbm" \
    "wayland-client|wayland-client|1.21.0|Cflags: -I\${pcfiledir}/../../include|Libs: " \
    "wayland-cursor|wayland-cursor|1.21.0|Cflags: -I\${pcfiledir}/../../include|Libs: " \
    "wayland-egl|wayland-egl|1.21.0|Cflags: -I\${pcfiledir}/../../include|Libs: " \
    "wayland-scanner|wayland-scanner|1.21.0||" \
    "egl|egl|1.5|Cflags: -I\${pcfiledir}/../../include|Libs: " \
    "xkbcommon|xkbcommon|1.6.0|Cflags: -I\${pcfiledir}/../../include|Libs: " \
    "glesv2|glesv2|3.2|Cflags: -I\${pcfiledir}/../../include|Libs: "; do
    IFS='|' read -r name pcname ver cflags libs <<< "$spec"
    { echo "Name: $name"
      echo "Description: $name (L0-7 board sysroot)"
      echo "Version: $ver"
      if [ -n "$cflags" ]; then echo "$cflags"; fi
      if [ -n "$libs" ]; then echo "$libs"; fi
    } > "$SYSB/usr/lib/pkgconfig/$pcname.pc"
  done
  # SDL only needs the scanner path from this .pc — point at the host binary
  # (protocol generation is a build-time, native-arch step).
  echo "wayland_scanner=/usr/bin/wayland-scanner" >> "$SYSB/usr/lib/pkgconfig/wayland-scanner.pc"
fi

# --- phase 2: Board-SDL2 (kmsdrm + wayland + GLES2, static lib) ---------------
if [ ! -e "$PREFIX_GL/lib/libSDL2.a" ]; then
  log "building SDL2 GL flavour (kmsdrm+wayland+gles2) with the musl cross gcc"
  dpkg -s libxkbcommon-dev >/dev/null 2>&1 || \
    apt-get install -y --no-install-recommends libxkbcommon-dev
  rm -rf "$WORK/SDL2-2.30.11-gl"
  mkdir -p "$WORK/SDL2-2.30.11-gl"
  tar xf "$SDL2_SRC" -C "$WORK/SDL2-2.30.11-gl" --strip-components=1
  cd "$WORK/SDL2-2.30.11-gl"
  CC=$TC/bin/aarch64-linux-musl-gcc \
  PKG_CONFIG_LIBDIR=$SYSB/usr/lib/pkgconfig \
  CFLAGS="-O2 -fPIC -I$SYSB/usr/include -I$SYSB/usr/include/libdrm" \
  LDFLAGS="-L$SYSB/usr/lib" \
  ./configure --host=aarch64-linux-musl --prefix="$PREFIX_GL" \
    --disable-shared --enable-static \
    --enable-video-dummy --enable-renderer-software \
    --enable-video-kmsdrm --enable-video-wayland \
    --enable-video-opengles2 \
    --disable-video-x11 --disable-video-vivante --disable-video-rpi \
    --disable-oss --disable-alsa --disable-pulseaudio --disable-jack \
    --disable-pipewire --disable-sndio --disable-dbus --disable-ibus \
    --disable-udev --disable-libdecor \
    > "$LOGS/sdl2-gl-configure.log" 2>&1
  make -j"$(nproc)" > "$LOGS/sdl2-gl-make.log" 2>&1
  make install > "$LOGS/sdl2-gl-install.log" 2>&1
  cd "$ROOT"
fi

# --- phase 2b: static aarch64-musl libxkbcommon (real build, L0-8 — replaces
# the L0-7 weak-symbol link stub) ----------------------------------------------
# SDL 2.30's wayland backend calls libxkbcommon directly (keyboard state, text
# input, dead-key compose). Upstream builds with meson/python only — the family
# rule forbids Python, so we hand-compile the committed C sources with the musl
# cross gcc: the release tarball ships everything except the bison parser
# (generated here; scanner.c and ks_tables.h are committed). config.h mirrors
# meson's defaults for a musl target (headers in the board sysroot are the same
# 1.7.0 from the Debian dev package). The .a drops in where the stub lived —
# the GL toolchain already links -lxkbcommon.
if [ ! -e "$PREFIX_GL/lib/xkbcommon-real-$XKBC_VER.stamp" ]; then
  log "building static libxkbcommon $XKBC_VER (aarch64-musl, no-python hand build)"
  command -v bison >/dev/null 2>&1 || die "bison is required to generate the xkbcomp parser"
  if [ ! -s "$XKBC_TARBALL" ]; then
    mkdir -p "$WORK/dl"
    for url in \
      "https://codeload.github.com/xkbcommon/libxkbcommon/tar.gz/refs/tags/xkbcommon-$XKBC_VER" \
      "https://gitlab.freedesktop.org/libxkbcommon/libxkbcommon/-/archive/xkbcommon-$XKBC_VER/libxkbcommon-xkbcommon-$XKBC_VER.tar.gz"; do
      log "fetching $url"
      if HTTPS_PROXY=${TOD_HTTPS_PROXY:-http://127.0.0.1:40001} \
         HTTP_PROXY=${TOD_HTTP_PROXY:-http://127.0.0.1:40001} \
         curl -fsSL --connect-timeout 20 -o "$XKBC_TARBALL" "$url"; then
        break
      fi
      rm -f "$XKBC_TARBALL"
    done
    [ -s "$XKBC_TARBALL" ] || die "no libxkbcommon tarball — set TOD_XKBC_SRC to libxkbcommon-$XKBC_VER.tar.gz"
  fi
  XKBC_DIR=$WORK/libxkbcommon-$XKBC_VER
  rm -rf "$XKBC_DIR"; mkdir -p "$XKBC_DIR"
  tar xf "$XKBC_TARBALL" -C "$XKBC_DIR" --strip-components=1
  cd "$XKBC_DIR" || die "cd $XKBC_DIR"
  # config.h equivalent of meson.build's defaults (checked against 1.7.0):
  # musl provides strndup/asprintf/vasprintf/secure_getenv; no eaccess variant
  # is declared — utils.h falls back to access(). xkb paths are runtime-
  # overrideable via XKB_CONFIG_ROOT; the board sets its own when needed.
  { echo '#define EXIT_INVALID_USAGE 2'
    echo "#define LIBXKBCOMMON_VERSION \"$XKBC_VER\""
    echo '#define _GNU_SOURCE 1'
    echo '#define DFLT_XKB_CONFIG_ROOT "/usr/share/X11/xkb"'
    echo '#define DFLT_XKB_CONFIG_EXTRA_PATH "/etc/xkb"'
    echo '#define XLOCALEDIR "/usr/share/X11/locale"'
    echo '#define DEFAULT_XKB_RULES "evdev"'
    echo '#define DEFAULT_XKB_MODEL "pc105"'
    echo '#define DEFAULT_XKB_LAYOUT "us"'
    echo '#define DEFAULT_XKB_VARIANT NULL'
    echo '#define DEFAULT_XKB_OPTIONS NULL'
    echo '#define HAVE_UNISTD_H 1'
    echo '#define HAVE_STRNDUP 1'
    echo '#define HAVE_ASPRINTF 1'
    echo '#define HAVE_VASPRINTF 1'
    echo '#define HAVE_SECURE_GETENV 1'
    echo '#define HAVE___BUILTIN_EXPECT 1'
  } > config.h
  # -p _xkbcommon_ mirrors meson's yacc_gen (symbol prefix; the committed
  # scanner.c provides _xkbcommon_lex — without the prefix yyparse looks for
  # plain yylex and the link fails)
  bison --defines=src/xkbcomp/parser.h -o src/xkbcomp/parser.c \
        -p _xkbcommon_ src/xkbcomp/parser.y \
    || die "bison failed on src/xkbcomp/parser.y"
  mkdir -p objs
  for f in compose/parser.c compose/paths.c compose/state.c compose/table.c \
           xkbcomp/action.c xkbcomp/ast-build.c xkbcomp/compat.c xkbcomp/expr.c \
           xkbcomp/include.c xkbcomp/keycodes.c xkbcomp/keymap.c \
           xkbcomp/keymap-dump.c xkbcomp/keywords.c xkbcomp/parser.c \
           xkbcomp/rules.c xkbcomp/scanner.c xkbcomp/symbols.c \
           xkbcomp/types.c xkbcomp/vmod.c xkbcomp/xkbcomp.c \
           atom.c context.c context-priv.c keysym.c keysym-utf.c keymap.c \
           keymap-priv.c state.c text.c utf8.c utils.c util-list.c; do
    o=objs/$(echo "$f" | tr / _).o
    # shellcheck disable=SC2086  # word-splitting intended, list is literal
    $TC/bin/aarch64-linux-musl-gcc -O2 -fPIC -std=gnu11 \
      -I src -I include -I . -c "src/$f" -o "$o" \
      > "$LOGS/xkbcommon-compile.log" 2>&1 \
      || { tail -20 "$LOGS/xkbcommon-compile.log"; die "libxkbcommon build failed: $f"; }
  done
  rm -f "$PREFIX_GL/lib/libxkbcommon.a"   # never ar over an L0-7 stub remnant
  $TC/bin/aarch64-linux-musl-ar rcs "$PREFIX_GL/lib/libxkbcommon.a" objs/*.o
  echo "$XKBC_VER static musl (tools/vim1s-build.sh phase 2b)" \
    > "$PREFIX_GL/lib/xkbcommon-real-$XKBC_VER.stamp"
  cd "$ROOT" || die "cd back to $ROOT"
fi

# --- phase 3: configure + build both tod trees -------------------------------
build_tree() { # $1=toolchain  $2=builddir
  log "cmake configure+build $2"
  cmake -S "$ROOT" -B "$ROOT/$2" -G Ninja -DCMAKE_BUILD_TYPE=Release \
        -DCMAKE_TOOLCHAIN_FILE="$ROOT/cmake/$1" > "$LOGS/$2-configure.log" 2>&1
  cmake --build "$ROOT/$2" -j"$(nproc)" > "$LOGS/$2-build.log" 2>&1
}
# No existence stamps here on purpose: cmake/ninja are incremental, so a plain
# rebuild always picks up changed sources/tests — stale-binary gates are a
# review finding (pre-commit 2026-11-17), never reintroduce skip guards.
build_tree toolchain-vim1s-static.cmake build-vim1s-static
build_tree toolchain-vim1s-gl.cmake build-vim1s-gl

# --- phase 4: VIM1S-class cgroup cross-ctest (qemu) ---------------------------
if [ "${1:-all}" = "all" ] || [ "${1:-all}" = "run-qemu" ]; then
  log "cross-ctest under qemu in the VIM1S-class cgroup (4 cpus / 1800M)"
  systemd-run --scope --quiet -p CPUQuota=400% -p MemoryMax=1800M \
    ctest --test-dir "$ROOT/build-vim1s-static" --output-on-failure \
    > "$LOGS/qemu-ctest.log" 2>&1 || { tail -40 "$LOGS/qemu-ctest.log"; exit 1; }
  tail -n +1 "$LOGS/qemu-ctest.log" | grep -E "tests passed|Failed"
fi
log "done: build-vim1s-static/ (qemu+board) and build-vim1s-gl/ (board GL gate)"
