#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
set -eu

usage() {
    printf 'Usage: %s --version V --out DIR [--mods-dir DIR]\n' "${0##*/}" >&2
    exit 2
}

fail() {
    printf 'Error: %s\n' "$*" >&2
    exit 1
}

version= out= mods_dir=
while [ "$#" -gt 0 ]; do
    [ "$#" -ge 2 ] && [ -n "$2" ] || usage
    case "$1" in
        --version) version=$2 ;;
        --out) out=$2 ;;
        --mods-dir) mods_dir=$2 ;;
        *) usage ;;
    esac
    shift 2
done
case "$version" in
    ''|*[!A-Za-z0-9._+-]*) usage ;;
esac
[ -n "$out" ] || usage

export PATH="/opt/homebrew/bin:$PATH"
[ "$(uname -s)" = Darwin ] || fail 'Run this script on macOS.'
[ "$(uname -m)" = arm64 ] || fail 'Use a native Apple Silicon arm64 shell.'

cc=
for n in 16 15 14 13 12; do
    for candidate in "/opt/homebrew/bin/gcc-$n" "/opt/homebrew/opt/gcc@$n/bin/gcc-$n"; do
        [ -x "$candidate" ] || continue
        compiler_info=$("$candidate" -v 2>&1) || continue
        case "$compiler_info" in
            *'gcc version '*)
                cc=$candidate
                break 2 ;;
        esac
    done
done
[ -n "$cc" ] || fail 'Homebrew GNU GCC 16 through 12 is required (brew install gcc).'

for tool in cmake ninja otool lipo install_name_tool codesign hdiutil shasum strings perl; do
    command -v "$tool" >/dev/null 2>&1 || fail "Required tool not found: $tool"
done
if [ -n "$mods_dir" ]; then
    [ -d "$mods_dir/aklimovich-1.8" ] && [ -d "$mods_dir/extras" ] ||
        fail "Expected aklimovich-1.8/ and extras/ in $mods_dir"
    mods_dir=$(CDPATH='' cd -- "$mods_dir" && pwd -P)
fi

repo_dir=$(CDPATH='' cd -- "$(dirname "$0")/.." && pwd -P)
mkdir -p -- "$out"
out=$(CDPATH='' cd -- "$out" && pwd -P)
TMPDIR=${TMPDIR:-/tmp}
export TMPDIR
work=$(mktemp -d "$TMPDIR/.todport-macos.XXXXXX")
trap 'rm -rf "$work"' 0
trap 'exit 1' HUP INT TERM

build=$work/build
cmake -S "$repo_dir" -B "$build" -G Ninja \
    -DCMAKE_BUILD_TYPE=Release -DCMAKE_C_COMPILER="$cc" \
    -DCMAKE_PREFIX_PATH='/opt/homebrew/opt/sdl2;/opt/homebrew' \
    -DCMAKE_OSX_ARCHITECTURES=arm64 -DCMAKE_OSX_DEPLOYMENT_TARGET=11.0
cmake --build "$build" --target todport todport-setup todport-setup-gui

dmg_root=$work/dmg
app="$dmg_root/Throne of Darkness.app"
res=$app/Contents/Resources/todport
mkdir -p "$app/Contents/MacOS" "$res/bin" "$res/lib" "$res/manifests" "$res/mods"
cp "$repo_dir"/manifests/*.sha256 "$res/manifests/"
cp "$repo_dir/LICENSE" "$repo_dir/README.md" "$repo_dir/CREDITS.md" "$res/"

macho_paths() {
    commands=$(otool -arch arm64 -l "$1") || return 1
    printf '%s\n' "$commands" | awk -v kind="$2" '
        $1 == "cmd" { cmd = $2 }
        (kind == "rpath" && cmd == "LC_RPATH" && $1 == "path") ||
        (kind == "import" && cmd ~ /^LC_(LOAD|LOAD_WEAK|REEXPORT|LOAD_UPWARD|LAZY_LOAD)_DYLIB$/ && $1 == "name") {
            sub(/^[[:space:]]*(path|name)[[:space:]]+/, "")
            sub(/ \(offset [0-9]+\)$/, "")
            print
        }'
}

expand_path() {
    case "$1" in
        @loader_path/*) printf '%s/%s\n' "${2%/*}" "${1#*/}" ;;
        @executable_path/*) printf '%s/%s\n' "$exe_dir" "${1#*/}" ;;
        /*) printf '%s\n' "$1" ;;
        *) return 1 ;;
    esac
}

resolve_import() (
    case "$1" in
        @rpath/*)
            while IFS= read -r dir; do
                [ -n "$dir" ] || continue
                candidate=$dir/${1#*/}
                if [ -f "$candidate" ]; then
                    printf '%s\n' "$candidate"
                    exit 0
                fi
            done <<EOF
$3
EOF
            exit 1 ;;
        *)
            candidate=$(expand_path "$1" "$2") || exit 1
            [ -f "$candidate" ] || exit 1
            printf '%s\n' "$candidate" ;;
    esac
)

# Resolve imports before moving files, including runpaths inherited from loaders.
bundle_imports() (
    importer=$1
    while IFS= read -r ancestor; do
        if [ -n "$ancestor" ] && /bin/test "$importer" -ef "$ancestor"; then
            exit 0
        fi
    done <<EOF
$3
EOF
    active="$importer
$3"
    rpaths=$(macho_paths "$importer" rpath)
    paths=$(
        while IFS= read -r path; do
            if expanded=$(expand_path "$path" "$importer"); then
                printf '%s\n' "$expanded"
            fi
        done <<EOF
$rpaths
EOF
        printf '%s\n' "$2"
    )
    imports=$(macho_paths "$importer" import)
    while IFS= read -r dep; do
        case "$dep" in ''|/System/*|/usr/lib/*) continue ;; esac
        source=$(resolve_import "$dep" "$importer" "$paths") ||
            fail "Cannot resolve $dep imported by $importer"
        dest=$res/lib/${dep##*/}
        if [ -f "$dest" ]; then
            cmp -s "$source" "$dest" || fail "Conflicting libraries for ${dep##*/}"
        else
            cp -L "$source" "$dest"
            chmod u+w "$dest"
        fi
        bundle_imports "$source" "$paths" "$active"
    done <<EOF
$imports
EOF
)

for binary in "$build/todport" "$build/installer/todport-setup" "$build/installer/todport-setup-gui"; do
    exe_dir=${binary%/*}
    bundle_imports "$binary" '' ''
    cp "$binary" "$res/bin/"
done

# sdl2-compat probes @loader_path/libSDL3.dylib and DYLD_FALLBACK_LIBRARY_PATH.
for sdl2 in "$res/lib/"libSDL2*.dylib; do
    [ -f "$sdl2" ] || continue
    if otool -L "$sdl2" | grep -qF libSDL3 || strings "$sdl2" | grep -qF libSDL3; then
        sdl3=$res/lib/libSDL3.0.dylib
        sdl3_alias=$res/lib/libSDL3.dylib
        if [ ! -f "$sdl3" ] && [ -f "$sdl3_alias" ]; then
            mv "$sdl3_alias" "$sdl3"
        fi
        if [ ! -f "$sdl3" ]; then
            exe_dir=$build
            for candidate in /opt/homebrew/lib/libSDL3.0.dylib \
                /opt/homebrew/opt/sdl3/lib/libSDL3.0.dylib /usr/local/lib/libSDL3.0.dylib; do
                [ -f "$candidate" ] || continue
                cp -L "$candidate" "$sdl3"
                chmod u+w "$sdl3"
                bundle_imports "$candidate" '' ''
                break
            done
        fi
        [ -f "$sdl3" ] || fail 'sdl2-compat requires libSDL3.0.dylib (brew install sdl3).'
        if [ -f "$sdl3_alias" ]; then
            cmp -s "$sdl3" "$sdl3_alias" || fail "Conflicting libraries for ${sdl3_alias##*/}"
        fi
        ln -sf libSDL3.0.dylib "$sdl3_alias"
        break
    fi
done

for binary in "$res/bin/"* "$res/lib/"*; do
    [ -f "$binary" ] && [ ! -L "$binary" ] || continue
    archs=$(lipo -archs "$binary")
    if [ "$archs" != arm64 ]; then
        lipo "$binary" -thin arm64 -output "$work/arm64"
        mv "$work/arm64" "$binary"
        chmod 755 "$binary"
    fi
    case "$binary" in
        "$res/lib/"*)
            install_name_tool -id "@loader_path/${binary##*/}" "$binary"
            prefix=@loader_path ;;
        *) prefix=@executable_path/../lib ;;
    esac
    imports=$(macho_paths "$binary" import)
    while IFS= read -r dep; do
        case "$dep" in ''|/System/*|/usr/lib/*) continue ;; esac
        [ -f "$res/lib/${dep##*/}" ] || fail "Unbundled import $dep in $binary"
        rewritten=$prefix/${dep##*/}
        if [ "$dep" != "$rewritten" ]; then
            install_name_tool -change "$dep" "$rewritten" "$binary"
        fi
    done <<EOF
$imports
EOF
    # All imports now use system paths or the bundle, so no build-machine rpaths are needed.
    rpaths=$(macho_paths "$binary" rpath)
    while IFS= read -r path; do
        [ -n "$path" ] || continue
        install_name_tool -delete_rpath "$path" "$binary"
    done <<EOF
$rpaths
EOF
    linked=$(cd "${binary%/*}" && otool -L "${binary##*/}")
    case "$linked" in
        *'/opt/homebrew'*) fail "Homebrew path remains in $binary" ;;
    esac
    codesign --force --sign - "$binary"
done

cat > "$app/Contents/MacOS/Throne of Darkness" <<'EOF'
#!/bin/sh
set -eu
here=$(CDPATH='' cd -- "$(dirname "$0")" && pwd -P)
res=$here/../Resources/todport
export DYLD_FALLBACK_LIBRARY_PATH="$res/lib${DYLD_FALLBACK_LIBRARY_PATH:+:$DYLD_FALLBACK_LIBRARY_PATH}"
data="$HOME/Library/Application Support/Throne of Darkness"
pointer=$data/install-location.txt
if [ -f "$pointer" ]; then
    location=
    IFS= read -r location < "$pointer" || :
    case "$location" in
        /*) if [ -f "$location/settings.ini" ]; then data=$location; fi ;;
    esac
fi
if [ -f "$data/settings.ini" ]; then
    cd "$data"
    exec "$res/bin/todport" --settings settings.ini "$@"
fi
TODSETUP_PACKAGE=$res exec "$res/bin/todport-setup-gui"
EOF
chmod +x "$app/Contents/MacOS/Throne of Darkness"

cat > "$app/Contents/Info.plist" <<EOF
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0">
<dict>
    <key>CFBundleName</key><string>Throne of Darkness</string>
    <key>CFBundleExecutable</key><string>Throne of Darkness</string>
    <key>CFBundleIdentifier</key><string>dev.goodoldgames.todport</string>
    <key>CFBundleVersion</key><string>$version</string>
    <key>CFBundleShortVersionString</key><string>$version</string>
    <key>CFBundlePackageType</key><string>APPL</string>
    <key>LSMinimumSystemVersion</key><string>11.0</string>
    <key>NSHighResolutionCapable</key><true/>
</dict>
</plist>
EOF

ln -s /Applications "$dmg_root/Applications"
cat > "$dmg_root/README-macOS.txt" <<'EOF'
Throne of Darkness for Apple Silicon

1. Drag Throne of Darkness.app to Applications.
2. Right-click the app and choose Open the first time. The app is ad-hoc
   signed and has not been notarized. If macOS blocks it, use Open Anyway
   in System Settings under Privacy & Security.
3. In Setup, select the folder containing your GOG 1.2.18 Windows copy of
   Throne of Darkness. The Install folder defaults to
   ~/Library/Application Support/Throne of Darkness; no manual change is needed.
   Setup copies the game files into that folder.
4. After installation, close Setup and reopen Throne of Darkness.app to play.
EOF

package_dmg() {
    name=todport-$version-macos-arm64$1
    codesign --force --deep --sign - "$app"
    hdiutil create -volname "$2" -srcfolder "$dmg_root" -format UDZO "$work/$name.dmg"
    (cd "$work" && shasum -a 256 "$name.dmg" > "$name.dmg.sha256")
}

package_dmg '' 'Throne of Darkness'
if [ -n "$mods_dir" ]; then
    cp -R "$mods_dir/aklimovich-1.8" "$mods_dir/extras" "$res/mods/"
    package_dmg -all-mods 'Throne of Darkness (All Mods)'
fi

smoke_run() (
    cd "$res" || exit 1
    perl -e 'alarm 20; $ENV{DYLD_FALLBACK_LIBRARY_PATH} = shift @ARGV; exec @ARGV or die "exec $ARGV[0]: $!\n";' "$res/lib" "$res/bin/todport" "$@"
)

printf '%s\n' 'SMOKE TEST: staged todport'
smoke_run --version || fail 'Staged todport --version failed or exceeded 20 seconds.'
replay=$(smoke_run --replay 2000 --seed 1) ||
    fail 'Staged todport replay failed or exceeded 20 seconds.'
printf '%s\n' "$replay"
case "$replay" in
    *'digest=0x370001a4599f5b06'*) ;;
    *) fail 'Staged todport replay digest mismatch.' ;;
esac

mv -f "$work/"*.dmg "$work/"*.dmg.sha256 "$out/"
