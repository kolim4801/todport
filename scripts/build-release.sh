#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
set -eu

usage() {
    printf 'Usage: %s --version V [--arch x86_64|aarch64|both] [--out DIR] [--mods-dir DIR]\n' "${0##*/}" >&2
    exit 2
}
fail() { printf 'Error: %s\n' "$*" >&2; exit 1; }

version= arch=x86_64 out=dist mods_dir=
while [ "$#" -gt 0 ]; do
    case $1 in
        --help|-h) usage ;;
        --version|--arch|--out|--mods-dir)
            [ "$#" -ge 2 ] && [ -n "$2" ] || usage
            case $1 in
                --version) version=$2 ;;
                --arch) arch=$2 ;;
                --out) out=$2 ;;
                --mods-dir) mods_dir=$2 ;;
            esac
            shift 2 ;;
        *) usage ;;
    esac
done
case $version in ''|*[!A-Za-z0-9._+-]*) usage ;; esac
case $arch in x86_64|aarch64|both) ;; *) usage ;; esac
case $arch in
    aarch64|both)
        [ -n "${TOD_AARCH64_SYSROOT:-}" ] && [ -d "$TOD_AARCH64_SYSROOT" ] ||
            fail 'Set TOD_AARCH64_SYSROOT to an aarch64 Debian/Ubuntu sysroot containing libSDL2-dev (e.g. made with debootstrap --arch=arm64 + apt install libsdl2-dev)' ;;
esac
for tool in uname cmake ninja tar gzip sha256sum readelf awk mktemp sed wc; do
    command -v "$tool" >/dev/null 2>&1 || fail "Required tool not found: $tool"
done
[ "$(uname -s)" = Linux ] && [ "$(uname -m)" = x86_64 ] || fail 'Requires an x86_64 Linux host'
case $arch in
    x86_64) arches=x86_64 ;;
    aarch64) arches=aarch64 ;;
    both) arches='x86_64 aarch64' ;;
esac
for target_arch in $arches; do
    case $target_arch in
        x86_64) strip_tool=x86_64-linux-gnu-strip ;;
        aarch64)
            strip_tool=aarch64-linux-gnu-strip
            command -v aarch64-linux-gnu-gcc >/dev/null 2>&1 || fail 'Required tool not found: aarch64-linux-gnu-gcc' ;;
    esac
    command -v "$strip_tool" >/dev/null 2>&1 || fail "Required tool not found: $strip_tool"
done
repo_dir=$(CDPATH='' cd "$(dirname "$0")/.." && pwd)
TMPDIR=${TMPDIR-/tmp}
if [ ! -d "$TMPDIR" ] || [ ! -w "$TMPDIR" ]; then
    TMPDIR=${XDG_CACHE_HOME:-$HOME/.cache}/todport-build
    mkdir -p "$TMPDIR"
fi
[ -d "$TMPDIR" ] && [ -w "$TMPDIR" ] || fail "Temporary directory is not writable: $TMPDIR"
export TMPDIR
mkdir -p "$out"
out=$(CDPATH='' cd "$out" && pwd)
if [ -n "$mods_dir" ]; then
    [ -d "$mods_dir/aklimovich-1.8" ] && [ -d "$mods_dir/extras" ] || fail "Expected aklimovich-1.8/ and extras/ in $mods_dir"
    mods_dir=$(CDPATH='' cd "$mods_dir" && pwd)
fi
for target_arch in $arches; do
    build_dir=$repo_dir/build/release-$target_arch
    if [ "$target_arch" = aarch64 ]; then
        cmake -S "$repo_dir" -B "$build_dir" -G Ninja -DCMAKE_BUILD_TYPE=Release \
            -DCMAKE_TOOLCHAIN_FILE="$repo_dir/cmake/toolchain-aarch64-linux.cmake"
    else
        cmake -S "$repo_dir" -B "$build_dir" -G Ninja -DCMAKE_BUILD_TYPE=Release
    fi
    cmake --build "$build_dir" --target todport todport-setup todport-setup-gui
    if [ -n "$mods_dir" ]; then
        "$repo_dir/scripts/package-linux.sh" --build-dir "$build_dir" --arch "$target_arch" --version "$version" --out "$out" --mods-dir "$mods_dir"
    else
        "$repo_dir/scripts/package-linux.sh" --build-dir "$build_dir" --arch "$target_arch" --version "$version" --out "$out"
    fi
    name=todport-$version-linux-$target_arch
    "$repo_dir/scripts/make-run.sh" "$out/$name.tar.gz" --out "$out"
    if [ -n "$mods_dir" ]; then
        "$repo_dir/scripts/make-run.sh" "$out/$name-all-mods.tar" --out "$out"
    fi
done
ls -lh "$out"
printf '\nSHA-256 summary:\n'
for target_arch in $arches; do
    name=todport-$version-linux-$target_arch
    sha256sum "$out/$name.tar.gz" "$out/$name-light.run"
    if [ -n "$mods_dir" ]; then
        sha256sum "$out/$name-all-mods.tar" "$out/$name-all-mods.run"
    fi
done
