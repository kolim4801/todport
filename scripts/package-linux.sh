#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
set -eu

usage() {
    printf 'Usage: %s --build-dir DIR --arch x86_64|aarch64 --version V --out DIR [--mods-dir DIR]\n' "${0##*/}" >&2
    exit 2
}

fail() {
    printf '%s\n' "$*" >&2
    exit 1
}

build_dir=
arch=
version=
out=
mods_dir=
while [ "$#" -gt 0 ]; do
    [ "$#" -ge 2 ] || usage
    [ -n "$2" ] || usage
    case "$1" in
        --build-dir) build_dir=$2 ;;
        --arch) arch=$2 ;;
        --version) version=$2 ;;
        --out) out=$2 ;;
        --mods-dir) mods_dir=$2 ;;
        *) usage ;;
    esac
    shift 2
done

if [ -z "$build_dir" ] || [ -z "$out" ]; then
    usage
fi
case "$version" in
    ''|*[!A-Za-z0-9._+-]*) usage ;;
esac
case "$arch" in
    x86_64) strip_tool=x86_64-linux-gnu-strip ;;
    aarch64) strip_tool=aarch64-linux-gnu-strip ;;
    *) usage ;;
esac
command -v "$strip_tool" >/dev/null || fail "Missing strip tool: $strip_tool"

if [ -n "$mods_dir" ]; then
    if [ ! -d "$mods_dir/aklimovich-1.8" ] || [ ! -d "$mods_dir/extras" ]; then
        fail "Expected aklimovich-1.8/ and extras/ in $mods_dir"
    fi
    mods_dir=$(CDPATH='' cd -- "$mods_dir" && pwd)
fi

repo_dir=$(CDPATH='' cd -- "$(dirname -- "$0")/.." && pwd)
name=todport-$version-linux-$arch
mkdir -p -- "$out"
out=$(CDPATH='' cd -- "$out" && pwd)
if [ -e "$out/$name" ] || [ -L "$out/$name" ]; then
    fail "Package stage already exists: $out/$name"
fi

work=$(mktemp -d "$out/.package-linux.XXXXXX")
trap 'rm -rf -- "$work"' 0
trap 'exit 1' HUP INT TERM
stage=$work/$name
mkdir -p "$stage/bin" "$stage/manifests"

cp -- "$build_dir/todport" "$build_dir/installer/todport-setup" \
    "$build_dir/installer/todport-setup-gui" "$stage/bin/"
for binary in "$stage/bin/"*; do
    dynamic=$(LC_ALL=C readelf -d "$binary")
    printf '%s\n' "$dynamic" | awk -F '[][]' -v binary="${binary##*/}" '
        /\(NEEDED\)/ && $2 !~ /^(libc\.so\.6|libm\.so\.6|libpthread\.so\.0|libdl\.so\.2|librt\.so\.1|ld-linux-x86-64\.so\.2|ld-linux-aarch64\.so\.1|libSDL2-2\.0\.so\.0)$/ {
            printf "%s: unexpected DT_NEEDED library: %s\n", binary, $2
            failed = 1
        }
        END { exit failed }
    ' >&2
    "$strip_tool" "$binary"
done

cp "$repo_dir/manifests/gog-1.2.18-en-installed.sha256" "$stage/manifests/"
cp "$repo_dir/README.md" "$repo_dir/LICENSE" "$repo_dir/LICENSE-docs" \
    "$repo_dir/LEGAL.md" "$stage/"
if [ -f "$repo_dir/CREDITS.md" ]; then
    cp "$repo_dir/CREDITS.md" "$stage/"
fi
cp -R "$repo_dir/docs" "$stage/"
printf '%s\n' "$version" > "$stage/VERSION"

cat > "$stage/install" <<'EOF'
#!/bin/sh
CDPATH='' cd -- "$(dirname -- "$0")" || exit 1
exec bin/todport-setup "$@"
EOF
chmod +x "$stage/install"

cd "$work"
tar -czf "$name.tar.gz" "$name"
sha256sum "$name.tar.gz" > "$name.tar.gz.sha256"

if [ -n "$mods_dir" ]; then
    mkdir "$stage/mods"
    cp -R -- "$mods_dir/." "$stage/mods/"
    cat > "$stage/MODS-CREDITS.txt" <<'EOF'
Aklimovich Overhaul & Balance Patch v1.8 by Aklimovich.
See the accompanying documentation in mods/ for credits for the extras.
EOF
    tar -cf "$name-all-mods.tar" "$name"
    sha256sum "$name-all-mods.tar" > "$name-all-mods.tar.sha256"
fi

mv -T -- "$stage" "$out/$name"
mv -t "$out" -- "$name.tar.gz" "$name.tar.gz.sha256"
if [ -n "$mods_dir" ]; then
    mv -t "$out" -- "$name-all-mods.tar" "$name-all-mods.tar.sha256"
fi
