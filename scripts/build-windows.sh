#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
set -eu

usage() {
    printf 'Usage: %s --version V --out DIR [--mods-dir DIR] [--sdl2-prefix DIR]\n' "${0##*/}"
}
fail() { printf 'Error: %s\n' "$*" >&2; exit 1; }

version= out= mods_dir= sdl2_prefix=${TOD_WIN64_SDL2_PREFIX:-}
while [ "$#" -gt 0 ]; do
    case $1 in
        --help|-h) usage; exit 0 ;;
        --version|--out|--mods-dir|--sdl2-prefix)
            [ "$#" -ge 2 ] && [ -n "$2" ] || { usage >&2; exit 2; }
            case $1 in
                --version) version=$2 ;;
                --out) out=$2 ;;
                --mods-dir) mods_dir=$2 ;;
                --sdl2-prefix) sdl2_prefix=$2 ;;
            esac
            shift 2 ;;
        *) usage >&2; exit 2 ;;
    esac
done
case $version in *[!0-9.]*|'') fail 'Version must be numeric in X.Y.Z format (required for VIProductVersion)' ;; esac
printf '%s\n' "$version" | grep -Eq '^[0-9]+\.[0-9]+\.[0-9]+$' ||
    fail 'Version must be numeric in X.Y.Z format (required for VIProductVersion)'
[ -n "$out" ] || { usage >&2; exit 2; }
[ -n "$sdl2_prefix" ] || fail 'Set TOD_WIN64_SDL2_PREFIX or pass --sdl2-prefix to the MinGW SDL2 prefix'
[ -f "$sdl2_prefix/bin/SDL2.dll" ] || fail "SDL2.dll not found in $sdl2_prefix/bin"
sdl2_prefix=$(CDPATH='' cd "$sdl2_prefix" && pwd -P)
if [ -n "$mods_dir" ]; then
    [ -d "$mods_dir" ] || fail "Mods directory not found: $mods_dir"
    mods_dir=$(CDPATH='' cd "$mods_dir" && pwd -P)
fi
for tool in cmake ninja x86_64-w64-mingw32-strip makensis 7z sha256sum mktemp; do
    command -v "$tool" >/dev/null 2>&1 || fail "Required tool not found: $tool"
done
repo_dir=$(CDPATH='' cd "$(dirname "$0")/.." && pwd -P)
TMPDIR=${TMPDIR:-/tmp}
[ -d "$TMPDIR" ] && [ -w "$TMPDIR" ] || fail "Temporary directory is not writable: $TMPDIR"
TMPDIR=$(CDPATH='' cd "$TMPDIR" && pwd -P)
export TMPDIR
mkdir -p "$out"
out=$(CDPATH='' cd "$out" && pwd -P)
work_dir=$(mktemp -d "$TMPDIR/todport-win64.XXXXXXXX")
trap 'rm -rf "$work_dir"' 0
build_dir=$work_dir/build
stage=$work_dir/stage
mkdir -p "$stage/bin"
cmake -S "$repo_dir" -B "$build_dir" -G Ninja \
    -DCMAKE_TOOLCHAIN_FILE="$repo_dir/cmake/toolchain-mingw-w64.cmake" \
    -DCMAKE_BUILD_TYPE=Release -DTOD_WIN64_SDL2_PREFIX="$sdl2_prefix"
cmake --build "$build_dir" --target todport
cp "$build_dir/todport.exe" "$stage/bin/todport.exe"
x86_64-w64-mingw32-strip "$stage/bin/todport.exe"
cp "$sdl2_prefix/bin/SDL2.dll" "$stage/bin/SDL2.dll"
cp "$repo_dir/README.md" "$repo_dir/LICENSE" "$repo_dir/CREDITS.md" "$stage/"
cat > "$stage/README-WINDOWS.txt" <<'README'
Throne of Darkness native Windows port

Install the GOG release of Throne of Darkness (version 1.2.18), then run the
setup executable and select the GOG game directory. The game is read in place;
its original files are never modified. For portable use, extract the archive,
edit the game directory in settings.ini, and run Play.bat.

F11 toggles fullscreen. Shift+F11 cycles display modes (sharp2x, linear, sharp,
crt). F12 saves a PNG screenshot.

The installer supports silent installation with /S and optional /GOGDIR=,
/DISPLAY=, /DIFFICULTY=, /FULLSCREEN=, and /COOP= flags. Quote paths containing
spaces. Mods are included only in the all-mods build.
README
cat > "$stage/settings.ini" <<'SETTINGS'
[video]
display=sharp2x
width=800
height=600
vsync=1

[game]
dir=C:\GOG Games\Throne of Darkness
SETTINGS
cat > "$stage/Play.bat" <<'BATCH'
@echo off
cd /d "%~dp0"
"bin\todport.exe" --settings settings.ini %*
BATCH

name=todport-$version-win64
package_variant() {
    suffix=$1
    installer=$out/$name$suffix-setup.exe
    portable=$name-portable$suffix.zip
    if [ -n "$suffix" ]; then
        makensis -DTOD_VERSION="$version" -DTOD_STAGE="$stage" -DTOD_OUT_EXE="$installer" -DTOD_WITH_MODS "$repo_dir/installer/win64/todport-installer.nsi"
    else
        makensis -DTOD_VERSION="$version" -DTOD_STAGE="$stage" -DTOD_OUT_EXE="$installer" "$repo_dir/installer/win64/todport-installer.nsi"
    fi
    rm -f "$out/$portable"
    (cd "$stage" && 7z a -tzip "$out/$portable" bin README.md README-WINDOWS.txt LICENSE CREDITS.md settings.ini Play.bat ${suffix:+mods})
    (cd "$out" && sha256sum "$name$suffix-setup.exe" > "$name$suffix-setup.exe.sha256" && sha256sum "$portable" > "$portable.sha256")
}
package_variant ''
if [ -n "$mods_dir" ]; then
    mkdir -p "$stage/mods"
    cp -R "$mods_dir/." "$stage/mods/"
    cat >> "$stage/settings.ini" <<'SETTINGS'
mod_dir=mods\aklimovich-1.8
difficulty=easy
SETTINGS
    package_variant '-all-mods'
fi
