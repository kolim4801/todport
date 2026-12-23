#!/bin/sh
# Wrap a Linux release archive in a self-extracting installer.
set -eu

usage() { printf 'Usage: %s <todport-V-linux-ARCH[-all-mods].tar|.tar.gz> [--out DIR]\n' "$0"; }
archive= out=
while [ "$#" -gt 0 ]; do
    case $1 in
        --out) [ "$#" -ge 2 ] || { usage >&2; exit 2; }; out=$2; shift 2 ;;
        -h|--help) usage; exit 0 ;;
        -*) usage >&2; exit 2 ;;
        *) [ -z "$archive" ] || { usage >&2; exit 2; }; archive=$1; shift ;;
    esac
done
[ -f "$archive" ] || { usage >&2; exit 2; }
case $archive in
    *.tar.gz) base=${archive##*/}; base=${base%.tar.gz}; tar_z=z ;;
    *.tar) base=${archive##*/}; base=${base%.tar}; tar_z= ;;
    *) printf 'Expected a .tar.gz or .tar archive: %s\n' "$archive" >&2; exit 2 ;;
esac
pkg=$base
case $pkg in *-all-mods) pkg=${pkg%-all-mods} ;; esac
case $pkg in
    todport-*-linux-x86_64) arch=x86_64; version=${pkg#todport-}; version=${version%-linux-x86_64} ;;
    todport-*-linux-aarch64) arch=aarch64; version=${pkg#todport-}; version=${version%-linux-aarch64} ;;
    *) printf 'Invalid release archive name: %s\n' "$base" >&2; exit 2 ;;
esac
case $version in ''|*[!A-Za-z0-9._+-]*) printf 'Invalid version: %s\n' "$version" >&2; exit 2 ;; esac
if [ -n "$tar_z" ]; then
    [ "$base" = "$pkg" ] || { printf 'Compressed archive must be a light package\n' >&2; exit 2; }
    gzip -dc "$archive" | tar tf - "$pkg/install" >/dev/null
else
    [ "$base" = "$pkg-all-mods" ] || { printf 'Plain archive must be an all-mods package\n' >&2; exit 2; }
    tar tf "$archive" "$pkg/install" >/dev/null
fi
if command -v sha256sum >/dev/null 2>&1; then
    sha=$(sha256sum "$archive"); sha=${sha%% *}
elif command -v shasum >/dev/null 2>&1; then
    sha=$(shasum -a 256 "$archive"); sha=${sha%% *}
else
    printf 'sha256sum or shasum is required\n' >&2; exit 1
fi
bytes=$(wc -c < "$archive")
need_kb=$((bytes / 1024 + 262144))
[ -z "$tar_z" ] || need_kb=$((need_kb * 2))
[ -n "$out" ] || out=$(dirname "$archive")
mkdir -p "$out"
if [ -n "$tar_z" ]; then out_name=$pkg-light.run; else out_name=$pkg-all-mods.run; fi
run=$out/$out_name
TMPDIR=${TMPDIR-/tmp}
if [ ! -d "$TMPDIR" ] || [ ! -w "$TMPDIR" ]; then
    TMPDIR=${XDG_CACHE_HOME:-$HOME/.cache}/todport-build
    mkdir -p "$TMPDIR"
fi
[ -d "$TMPDIR" ] && [ -w "$TMPDIR" ] || { printf 'Temporary directory is not writable: %s\n' "$TMPDIR" >&2; exit 1; }
hdr=$(mktemp "$TMPDIR/todport-header.XXXXXX")
trap 'rm -f "$hdr"' 0
trap 'exit 1' HUP INT TERM
cat > "$hdr" <<EOF
#!/bin/sh
set -eu
ARCH='$arch'
VERSION='$version'
PKG_SUBDIR='$pkg'
TAR_Z='$tar_z'
EXPECTED_SHA256='$sha'
NEED_KB=$need_kb
PAYLOAD_LINE=@PAYLOAD_LINE@
EOF
cat >> "$hdr" <<'EOF'

usage() { printf 'Usage: %s [--gui | --cli [installer options] | -- installer options]\n' "$0"; }
if [ "${1:-}" = '--help' ]; then usage; exit 0; fi
HOST_ARCH=$(uname -m 2>/dev/null || printf unknown)
case $HOST_ARCH in arm64) HOST_ARCH=aarch64 ;; amd64) HOST_ARCH=x86_64 ;; esac
if [ "$HOST_ARCH" != "$ARCH" ] && [ "${TODPORT_IGNORE_ARCH:-0}" != 1 ]; then
    printf 'ERROR: Installer requires %s; this machine is %s.\n' "$ARCH" "$HOST_ARCH" >&2
    exit 1
fi
for tool in tail tar mktemp; do
    command -v "$tool" >/dev/null 2>&1 || { printf 'ERROR: %s is required.\n' "$tool" >&2; exit 3; }
done
if [ -n "$TAR_Z" ]; then
    command -v gzip >/dev/null 2>&1 || { printf 'ERROR: gzip is required.\n' >&2; exit 3; }
fi
TMP_BASE=${TMPDIR:-/tmp}
avail_kb=$(df -Pk "$TMP_BASE" 2>/dev/null | awk 'NR == 2 { print $4 }' || :)
case $avail_kb in
    ''|*[!0-9]*) ;;
    *) if [ "$avail_kb" -lt "$NEED_KB" ]; then
        TMP_BASE=${XDG_CACHE_HOME:-${HOME:?HOME is required}/.cache}/todport-setup-tmp
        mkdir -p "$TMP_BASE"
    fi ;;
esac
WORK_DIR=$(mktemp -d "$TMP_BASE/todport-installer.XXXXXX")
trap 'rm -rf "$WORK_DIR"' 0
trap 'exit 1' HUP INT TERM
if command -v sha256sum >/dev/null 2>&1; then
    ACTUAL_SHA=$(LC_ALL=C tail -n +"$PAYLOAD_LINE" "$0" | sha256sum)
elif command -v shasum >/dev/null 2>&1; then
    ACTUAL_SHA=$(LC_ALL=C tail -n +"$PAYLOAD_LINE" "$0" | shasum -a 256)
else
    printf 'ERROR: sha256sum or shasum is required to verify the payload.\n' >&2; exit 3
fi
ACTUAL_SHA=${ACTUAL_SHA%% *}
if [ "$ACTUAL_SHA" != "$EXPECTED_SHA256" ]; then
    printf 'ERROR: Payload SHA-256 mismatch; the installer is damaged.\n' >&2; exit 1
fi
if [ -n "$TAR_Z" ]; then
    LC_ALL=C tail -n +"$PAYLOAD_LINE" "$0" | gzip -dc | tar xf - -C "$WORK_DIR"
else
    LC_ALL=C tail -n +"$PAYLOAD_LINE" "$0" | tar xf - -C "$WORK_DIR"
fi
PKG_DIR=$WORK_DIR/$PKG_SUBDIR
TODPORT_PKG_DIR=$PKG_DIR
export TODPORT_PKG_DIR
case ${1:-} in
    --cli|--) shift; "$PKG_DIR/install" "$@"; exit $? ;;
    --gui) shift; [ "$#" -eq 0 ] || { usage >&2; exit 2; } ;;
    '') ;;
    *) "$PKG_DIR/install" "$@"; exit $? ;;
esac
if [ -z "${DISPLAY:-}" ] && [ -z "${WAYLAND_DISPLAY:-}" ]; then
    printf 'No graphical display found. Rerun with: %s --cli --auto --yes\n' "$0" >&2
    exit 1
fi
if "$PKG_DIR/bin/todport-setup-gui"; then exit 0; fi
printf 'Could not start the GUI; check that libsdl2 is installed. Alternatively, rerun with --cli --auto --yes.\n' >&2
exit 1
EOF
line=$(($(wc -l < "$hdr") + 1))
sed "s/@PAYLOAD_LINE@/$line/" "$hdr" > "$run.part"
cat "$archive" >> "$run.part"
chmod 755 "$run.part"
mv -f "$run.part" "$run"
if command -v sha256sum >/dev/null 2>&1; then
    (cd "$out" && sha256sum "$out_name" > "$out_name.sha256")
else
    (cd "$out" && shasum -a 256 "$out_name" > "$out_name.sha256")
fi
printf '%s\n' "$run"
