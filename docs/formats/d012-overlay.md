# D-012 Patch3.lot overlay

Each Aklimovich Overhaul v1.8 difficulty tier supplies one `Patch3.lot` selected by tier. Overlay resolution occurs only at load time, and the owner's base install remains byte-identical.
No mod payloads may ever enter the git repository, including `Patch3.lot` tier archives,
Wise installer binaries, or any packaged Patch 1.3.2 base-tree delta `.LOT` archives.
All such payloads remain strictly in external owner or staging storage outside git,
with only their SHA-256 digests recorded in `manifests/mods-staging.sha256`.

| Tier | Overlay file | SHA-256 prefix |
|---|---|---|
| First Playthrough (Easy) | `Patch3.lot` | `ea47a0f9…` |
| Second Playthrough (Medium) | `Patch3.lot` | `e6cd6d2d…` |
| Third Playthrough (Hard) | `Patch3.lot` | `58497b9b…` |

## Archive format

`Patch3.lot` is a standard Version 0 (Variant A) archive with framing
`[payload area ...][index region V bytes][u32le V]`. The unencrypted
index starts at `index_offset = filesize - 4 - V` and uses the standard
Version 0 block stream. Readers accept type-1 raw store and type-4 LZO1X-1
blocks. The observed Easy, Medium, and Hard tiers all start at `index_offset`
with the type-1 raw block header `01 ff ff ff ff` (`decomp = comp = 65536`),
immediately followed by `u32le 0xBEEFFACE`. This supersedes the earlier
off-index `0x5E` draft notes.
The root directory starts immediately after the magic, with implicit
`archive_flags = 0` and no flags field on the wire.

The standard Version 0 directory grammar applies recursively. Each
directory lists its file records first, then its named subdirectories.
Names are length-prefixed ASCII. Payload-bearing entries with bit `0x1` set store
`size` verbatim bytes at the absolute file `offset`, with no block
wrapper. Flag `0x4` marks a special entry with no payload. See the
[container and index grammar](lot.md) and the [block stream grammar](lot-codec.md).

## Mount order and resolution

The canonical base mount order follows `LoadSequence.lot`:
`LoadSequence.lot`, `Config.lot`, `Base.lot`, `Characters.lot`,
`Samurai.lot`, `Stream.lot`, `Quests.lot`, `World.lot`, `Patch2.lot`.
Mount any Patch 1.3.2 base-tree delta `.LOT` layers immediately after
`Patch2.lot`, in ascending ASCII byte order of the canonical layer filenames
pinned in `manifests/mods-staging.sha256` (for example, `Patch132_01.lot`,
`Patch132_02.lot`, …). Mount the selected difficulty tier's `Patch3.lot` last
when a tier is selected.
Resolve entries in mount order for each normalized path.

Normalize paths by replacing `\` with `/` and stripping leading separators.
Fold only ASCII `A`–`Z` (`0x41`–`0x5A`) to `a`–`z` (`0x61`–`0x7A`).
Compare non-ASCII UTF-8 bytes decoded from valid Version 1 UTF-16LE
byte-for-byte, with no locale-dependent or Unicode case mapping. This exact
rule governs in-archive duplicate file-path checks, file-vs-directory collision
checks, repeated-subdirectory merging, VFS lookup, overlay shadowing, and
`0x2` tombstone matching.

- A payload-bearing entry (`(entry_flags & 6u) == 0`) supersedes any earlier
  entry, including a tombstone, and restores the path if it was hidden.
- A tombstone (`entry_flags & 0x2`), with or without `0x4`, hides any earlier
  entry for that normalized path, including entries from `Patch2.lot`.
  Lookup and read both report not-found.
- A `0x4` no-payload marker without `0x2` leaves any earlier entry in effect.
  A readable earlier entry remains readable, and a tombstoned path remains
  hidden. If no earlier entry exists for that path, lookup exposes the marker
  as a visible metadata-only entry and payload reads fail with `NO_PAYLOAD`.

The mounted VFS indexes file entries (including `0x2` tombstones and `0x4`
markers) rather than empty archive directories, so VFS directories exist solely
as proper path prefixes of active visible files (while single-archive `.LOT`
open validation in [lot.md](lot.md) still rejects same-archive collisions with
explicit empty subdirectories). Across mounted layers, VFS resolution enforces
file-vs-directory disjointness over the combined active visible file set (after
applying `0x2` tombstones): if mounting a layer would leave both an active
visible file at a normalized path `P` and any active visible descendant under
`P/...` (in either layer direction), the mount fails closed, rejects the
conflicting layer, and leaves all previously mounted layers intact and usable.

The generic LOT reader supports unverified opens for local inspection and
verified opens. Every D-012 overlay mount, including `Patch3.lot` for the
selected tier and any hash-pinned 1.3.2 base-tree delta layer, must verify the
archive against its full pinned SHA-256 digest in `manifests/mods-staging.sha256`.
Reject any unverified, unpinned, missing, or digest-mismatched overlay and leave
previously mounted base archives usable. Every `.LOT` open, including both verified mounts and unverified local inspection opens, confirms that the target is
a regular file before opening it for reading. On Linux, obtain a non-opening
`O_PATH | O_CLOEXEC` descriptor and verify `S_ISREG` via `fstat`. Reopen the
pinned descriptor via `/proc/self/fd` with `O_RDONLY | O_NONBLOCK | O_CLOEXEC`.
Use `fstat` again to verify `S_ISREG` and matching `(st_dev, st_ino)` before
clearing `O_NONBLOCK` and reading. This rejects FIFOs without blocking and
rejects devices and other non-regular files without invoking device-open side
effects. Fail closed if the pinned reopen or either check fails, with no
fallback to reopening the original path.
Verification binds directly to the bytes used by the mount.

- Archives up to and including 64 MiB, including all `Patch3.lot` tiers, are
  read once into an immutable in-memory snapshot buffer. Verify the snapshot
  against the full pinned SHA-256 digest, then use it exclusively for index
  parsing and all subsequent entry reads.
- Archives over 64 MiB and up to the container maximum of 0x7fffffff bytes
  (2 GiB - 1) are verified by hashing the whole archive over the open descriptor
  against the full pinned SHA-256 digest.
  Distinct non-empty payload spans are strictly non-overlapping. Aliases sharing
  a non-empty payload `offset` must agree on both payload type (raw or compressed)
  and `size`, so they share one identical wire span `[offset, offset + wire_len)`.
  Mount-time authentication hashes each distinct payload span once in a single
  linear pass over the open descriptor, with `O(file_size)` total hashing work
  and no re-hashing of overlapping bytes or repeated work per alias.
  Authenticate the index bytes used for parsing, the trailer, and each payload
  span's SHA-256 digest and wire length from the same bytes fed into the
  whole-archive hash. On every subsequent payload read, read the authenticated
  wire length from the same descriptor and verify the span's SHA-256 against
  its authenticated digest before decoding or returning those bytes. Fail
  closed if a change to the backing file makes the span unreadable or causes
  verification to fail.

Any digest mismatch at open or read time fails closed and leaves previously
mounted base archives usable.

Saves and replays must record the base content fingerprint, the selected tier
ID, and the SHA-256 digests of every mounted overlay layer in the exact
canonical mount sequence above,
including the selected `Patch3.lot` tier and any additional verified 1.3.2
base-tree delta layers. Loading must verify the base content fingerprint, the
selected tier ID, and every recorded overlay SHA-256 digest in mount order.
Refuse any base-content or tier ID mismatch and any missing, extra, or
digest-mismatched overlay layer without silently rebasing the save or replay
onto other content.

Patch 1.3.2 prerequisite staging remains tracked separately as
`mods/thronepatch132beta.zip`. Never execute its Wise installer. Any
Wise-enumerated 1.3.2 base-tree deltas beyond `Patch3.lot` must be packaged
and mounted as additional verified `.LOT` overlay layers, pinned by full
SHA-256 in `manifests/mods-staging.sha256` and recorded in mount order in save
and replay metadata under the same verification rules as `Patch3.lot`. The
owner's base install remains byte-identical, and overlay resolution occurs
only at load time. No mod payloads may ever enter the git repository, including
`Patch3.lot` tier archives, Wise installer binaries, or any packaged Patch 1.3.2
base-tree delta `.LOT` archives. All such payloads remain strictly in external
owner or staging storage outside git, with only their SHA-256 digests recorded
in `manifests/mods-staging.sha256`.
