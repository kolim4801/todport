#!/bin/sh
# Export a single-commit public source snapshot.
# Usage: export-public-source.sh --out DIR [--ref REF] [--verify]
set -eu

usage() { sed -n '2,3s/^# //p' "$0"; }
die() { printf '%s\n' "$*" >&2; exit 1; }
out=
ref=HEAD
while [ "$#" -gt 0 ]; do
  case "$1" in
    --out) [ "$#" -ge 2 ] || die '--out requires a directory'; out=$2; shift ;;
    --ref) [ "$#" -ge 2 ] || die '--ref requires a ref'; ref=$2; shift ;;
    --verify) : ;; # Verification is always performed.
    -h|--help) usage; exit 0 ;;
    *) die "unknown option: $1" ;;
  esac
  shift
done
[ -n "$out" ] || die '--out requires a non-empty directory path'
[ -n "$ref" ] || die '--ref requires a non-empty ref'
git rev-parse --verify --end-of-options "${ref}^{tree}" >/dev/null 2>&1 || die "invalid ref: $ref"
case "$out" in /*) ;; *) out="./$out" ;; esac
if [ -e "$out" ] || [ -L "$out" ]; then
  [ -d "$out" ] && [ -r "$out" ] && [ -x "$out" ] || die "output must be an accessible directory: $out"
  for entry in "$out"/* "$out"/.[!.]* "$out"/..?*; do
    [ ! -e "$entry" ] && [ ! -L "$entry" ] || die "output directory is not empty: $out"
  done
fi
mkdir -p "$out"
scratch_root=${TMPDIR:-/tmp}
if ! mkdir -p "$scratch_root" 2>/dev/null || [ ! -w "$scratch_root" ]; then
  scratch_root=${XDG_CACHE_HOME:-$HOME/.cache}/todport-export
  mkdir -p "$scratch_root"
fi
scratch_dir=$(mktemp -d "$scratch_root/tod-export.XXXXXX")
archive=$scratch_dir/source.tar
trap 'rm -rf "$scratch_dir"' 0 HUP INT TERM
git archive --format=tar --output="$archive" "$ref"
tar -xf "$archive" -C "$out"
rm -rf "$scratch_dir"
trap - 0 HUP INT TERM
(
  cd "$out"
  rm -f -- AGENTS".md" manifests/mods-staging.sha256
  find . -type d \( -name 'build*' -o -name dist \) -prune -exec rm -rf {} +
)
version=$(sed -n 's/^[[:space:]]*project([[:space:]]*todport[[:space:]]\{1,\}VERSION[[:space:]]\{1,\}\([^[:space:])]*\).*/\1/p' "$out/CMakeLists.txt")
[ -n "$version" ] || die 'could not read project version from CMakeLists.txt'
git -C "$out" init -q -b main
git -C "$out" config user.name 'todport contributors'
git -C "$out" config user.email 'noreply@users.noreply.github.com'
git -C "$out" add -f -A
git -C "$out" commit -q -m "todport $version initial public release"
(
  cd "$out"
  # Assemble search terms so this script does not match its own checks.
  pattern='/'"srv/storage|michael"'weichhardt|BEGIN '"OPENSSH|BEGIN "'RSA|gh'"o_|gh"'p_|AGENTS'"\.md|aio"'-'
  if grep -rInE --exclude-dir=.git --exclude-dir=screenshots "$pattern" .; then
    die 'public export contains private references'
  else
    result=$?
    [ "$result" -eq 1 ] || die 'private-reference scan failed'
  fi
  bad=$(find . -path './.git' -prune -o -type f \( -size +5000000c -o -iname '*.lot' -o -iname '*.s8' -o -iname '*.slf' -o -iname '*.exe' -o -iname '*.dll' -o -iname '*.7z' -o -iname '*.zip' \) -print)
  [ -z "$bad" ] || die "public export contains prohibited files:
$bad"
  sh tools/check-clean.sh
  count=$(find . -path './.git' -prune -o -type f -print | wc -l | tr -d ' ')
  printf 'Files: %s\nCommit: %s\n' "$count" "$(git rev-parse HEAD)"
)
