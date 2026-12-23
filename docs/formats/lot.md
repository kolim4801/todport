# .LOT container and index

## Container

```
[payload area ...][index region V bytes][u32le V]
index_offset = filesize - 4 - V
```

Require `4 <= filesize <= 0x7fffffff` and `4 <= V <= 64 MiB`. Use widened
unsigned 64-bit (`uint64_t`) or overflow-checked subtraction arithmetic for
all container and span bounds checks. Never use unchecked 32-bit addition.
Require `(uint64_t)V + 4ULL <= (uint64_t)filesize` (equivalently,
`V <= filesize - 4`) before computing `index_offset = filesize - 4 - V`.

A zero-length raw entry has an empty span `[offset, offset)` and requires
`offset <= index_offset`. Every entry with a non-empty payload (any compressed
entry or non-zero-length raw entry) requires `offset < index_offset` and has
span `[offset, offset + span_len)`. For raw entries, `span_len` is `size`.
For compressed entries, it is the wire length including the block stream
terminator. Compute `next_distinct_offset` as the next offset in the sorted
unique offsets drawn strictly from non-empty payload-bearing entries. An entry
qualifies when `(entry_flags & 6u) == 0` and it is either compressed
(`(entry_flags & 1u) == 0`) or non-zero-length raw
(`(entry_flags & 1u) != 0 && size > 0`). Append `index_offset` as the final
sentinel. Non-payload entries (`(entry_flags & 6u) != 0`) and zero-length raw
entries (`size == 0`) never contribute offsets and therefore never split or
truncate another entry's payload span.

At every distinct payload offset with a non-empty payload, require
`(uint64_t)offset + (uint64_t)span_len <= (uint64_t)next_distinct_offset <= (uint64_t)index_offset`
for each non-empty span. Equivalently, check
`offset <= next_distinct_offset <= index_offset` before requiring
`span_len <= next_distinct_offset - offset`. Reject aliases sharing a non-empty
payload `offset` if they disagree on payload type (raw or compressed) or on
`size`.

The index begins as an unencrypted block stream. The decoded bytes contain
the index header and directory tree, with a stream switch for encrypted
Version 1 archives. See the [block stream and codec grammar](lot-codec.md).

## Index header

- **Version 0 (Variant A)** starts with `u32le 0xBEEFFACE`. The root directory
  follows immediately. There is no flags field, and `archive_flags = 0`.
- **Version 1 (Variant B)** starts with `u32le 1`, `u32le 0xBEEFFACE`, then
  `u32le archive_flags`. If bit 0 is clear, the root follows. If bit 0 is
  set, read `u32le key_obf`, compute `S = (uint32_t)(filesize - 4u - V)`
  and `initial_key = key_obf ^ (13u * S * S)` with unsigned 32-bit
  arithmetic. Consume the plaintext `0x00` block terminator at
  `index_offset + 19` and reopen at `index_offset + 20` with
  `encrypted = 1, key = initial_key` to read the root. Reset the key to
  `initial_key` at the start of every compressed entry payload stream.

## Directory records

Each directory starts with `u32le file_count`, followed by that many file
records. The field order depends on the version.

```
v0: ASCII name, u32le size, u32le offset, u32le entry_flags,
    u32le extra_len, extra_len bytes to skip
v1: UTF-16LE name, u32le entry_flags,
    [u32le size, u32le offset if (entry_flags & 6u) == 0],
    u32le extra_len, extra_len bytes to skip
```

Set `size = offset = 0` when Version 1 omits those fields. Next read
`u32le subdir_count`, then a name and a recursive directory record for
each subdirectory.
The root has depth 0, and each recursion increments depth by one, up to 64.

After parsing the root directory tree, incremental index readers must verify
that no unconsumed decoded bytes remain in the current block. Consume and
require the immediate `0x00` block-stream terminator, XORing the wire byte
with `(uint8_t)key` when encrypted. Reject extra trailing blocks and a missing
terminator. The wire cursor after consuming the terminator must equal the
exclusive end `index_offset + V`, leaving zero trailing wire bytes in the
index region before the 4-byte `V` trailer.

File and subdirectory names carry a `u8` byte length. A value of `0xFF`
means the length follows as `u16le`. Version 0 reads that many ASCII
bytes. Version 1 requires an even length and decodes half that many
UTF-16LE code units to UTF-8.

Both file names and subdirectory names must pass strict path-segment
validation. Each segment must be non-empty, must differ from `.` and `..`,
and must exclude `/`, `\`, `:`, NUL, control characters below `0x20`, and
`0x7F` (DEL). A segment must not end with `.` or space (`0x20`).
Version 0 ASCII also excludes all bytes `>= 0x7F`. Rejecting `:`, trailing
`.`, and trailing space prevents Windows alternate-data-stream addressing and
trailing-dot/space aliasing.

Lexical segment validation alone does not prevent symlink escapes on the host
filesystem. Single-entry extraction (`--extract <lot> <entry> --out <file>`)
writes only to an explicit caller-provided path. If `--out` is relative,
prepend the resolved current working directory. Reject `..` components in the
resulting path. Start the parent-directory walk at `/` and open `/` and each
component through the destination parent `dirfd` with `O_DIRECTORY | O_NOFOLLOW`.
Verify with `fstat` that `/` and every walked ancestor through `dirfd` inclusive
satisfy `(st_uid == geteuid() || st_uid == 0) && ((st_mode & 0022) == 0 || (st_mode & S_ISVTX) != 0)`.
Fail extraction if any check fails. Run this ancestor-trust check unconditionally
before both the `O_TMPFILE` path and the `0700` temporary-directory fallback,
so no untrusted user can rename or move any traversed ancestor outside the
requested directory tree prior to publication. Stage the payload
in an `O_TMPFILE` descriptor opened with mode `0600`, call `fsync` on it, and publish it exclusively
into the verified parent directory via
`linkat(AT_FDCWD, "/proc/self/fd/<fd>", dirfd, leaf, AT_SYMLINK_FOLLOW)`.
This form works without `CAP_DAC_READ_SEARCH`, which `AT_EMPTY_PATH` requires.
If opening with `O_TMPFILE` or linking through `/proc/self/fd` is unsupported or
unavailable (`ENOENT`, `EOPNOTSUPP`, `EXDEV`, `ENOSYS`, `EACCES`, `EPERM`, `EISDIR`,
`EINVAL`), use the `0700` temporary-directory fallback. Never fall back on
`EEXIST`. For the fallback, use
`mkdirat(dirfd, tmp_dir, 0700)` with an unpredictable name using a 64-bit
random hex nonce. Make at most 16 `mkdirat` attempts total, using a fresh
64-bit random nonce each time. Retry only when `errno == EEXIST` (name
collision). Any other error, such as `ENOSPC` or `EACCES`, fails immediately
without retry. Never remove a pre-existing directory.
Only single-threaded CLI tools such as `lotx` may temporarily set `umask(0077)`
around each `mkdirat(dirfd, tmp_dir, 0700)` call and immediately restore the
caller's `umask` after the call, whether it succeeds or fails. This creates
the staging directory atomically with exact mode `0700` even under a
restrictive caller mask such as `0777`. Restoring the caller's `umask` after
`mkdirat` still preserves any stricter caller `umask` for the extracted file
on non-ACL filesystems. Creating the staging directory with `0700` and the
staged payload with `0600` zeroes the group/ACL-mask and other mode bits, so
inherited default POSIX ACLs cannot grant read or write access to groups,
named ACL users or groups, or other users.
Multi-threaded processes must never call `umask()`,
even under a staging lock, because the process-wide mask affects concurrent
file creation on other threads. They must use `O_TMPFILE` or fail closed if
it is unavailable.

Once `mkdirat(dirfd, tmp_dir, 0700)` succeeds, the caller owns the newly
created empty directory and must clean it up as described below. Open
it with `openat(dirfd, tmp_dir, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC)`
as `tmp_dirfd`. Use `fstat(tmp_dirfd)` to verify `S_ISDIR(st_mode)`,
`st_uid == geteuid()`, and `(st_mode & 0777) == 0700`. Open
`"payload"` with
`openat(tmp_dirfd, "payload", O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0600)`,
stage and `fsync` it, and publish it exclusively via
`linkat(tmp_dirfd, "payload", dirfd, leaf, 0)`. Extraction never overwrites an existing
destination file. If the destination exists, `linkat` fails with `EEXIST`.
Do not use an overwriting `rename`. For the `O_TMPFILE` path, after exclusive
`linkat` succeeds, call `fsync` on the parent directory, treating `EINVAL`,
`ENOTSUP`, and `EROFS` as unsupported-sync success. If parent-directory
`fsync` fails with an I/O error, clean up only private staging artifacts and
return a non-zero error without unlinking the published destination. This
protects any concurrent replacement at that path.

In the `0700` fallback, always clean up on both success and failure once
`mkdirat` succeeds. After `linkat` succeeds, call `fsync(dirfd)` first.
Even if that sync fails, unlink `"payload"` inside `tmp_dirfd` if it was
created. Remove the empty staging directory with
`unlinkat(dirfd, tmp_dir, AT_REMOVEDIR)` and call `fsync(dirfd)` after the
removal attempt. This makes successful publication and staging-directory
removal durable before returning success. For both sync calls, treat
`EINVAL`, `ENOTSUP`, and
`EROFS` as unsupported-sync success. If cleanup or either sync fails, return
a non-zero error without unlinking the already-published destination.
Cleanup relies on the trusted parent directory invariant and the random name,
avoiding a check-then-act race. Tolerate `ENOENT` only when the corresponding
cleanup is already complete. Successful cleanup leaves neither a hidden
temporary directory nor a second hard link to the extracted file. Close any
opened staging descriptors.

When mapping archive paths onto host filesystems, reject the Windows-illegal
filename characters `< > " | ? *` and the reserved device names `CON`, `PRN`,
`AUX`, `NUL`, `CONIN$`, `CONOUT$`, `COM0`–`COM9`, `LPT0`–`LPT9`, `COM¹`, `COM²`, `COM³`, `LPT¹`,
`LPT²`, and `LPT³` (superscript digits `U+00B9`, `U+00B2`, `U+00B3`). Match
reserved names case-insensitively both as bare names and as the stem before
the first `.`, trimming trailing spaces and dots from the stem before matching
(for example, `NUL.txt`, `NUL .txt`, and `COM¹.cfg`).

`lotx` currently implements single-entry `--extract` only. Any future recursive
extractor must run only into a freshly created private caller-owned `0700`
destination root. Before creating it, verify every ancestor directory from
`/` through the root's parent using race-free, symlink-free descriptor-relative
traversal. Each ancestor must be owned by `geteuid()` or `0` and must satisfy
`(st_mode & 0022) == 0` unless `S_ISVTX` is set. Verify the opened root with
`fstat`, requiring `S_ISDIR(st_mode)`, `st_uid == geteuid()`, and
`(st_mode & 0077) == 0`. Use exclusively race-free operations relative to
directory descriptors or handles anchored at that root. At every nested
subdirectory step, create with `mkdirat` and open relative to the verified
parent fd using `openat2` with `RESOLVE_BENEATH | RESOLVE_NO_SYMLINKS` on Linux
where available, or single-component `openat(..., O_DIRECTORY | O_NOFOLLOW)`.
Verify each opened subdirectory with `fstat`, requiring `S_ISDIR(st_mode)` and
`st_uid == geteuid() && (st_mode & 0022) == 0`. These checks prevent another
user from moving an opened subdirectory outside the root before publication.
Publish each file using the same private
staging protocol. Use `O_TMPFILE` with publication via `/proc/self/fd`, or
use a verified `0700` staging subdirectory inside the trusted opened
destination directory fd. Call `fsync` on the staged payload, then publish
with exclusive `linkat` into the verified parent directory fd. Never expose
partial output at the final pathname or unlink an already-published
destination. On Windows, use equivalent handle-relative staging, exclusive
publication, and cleanup, rejecting reparse points in relative handle opens.

Normalize paths by replacing `\` with `/` and stripping leading separators.
Fold only ASCII `A`–`Z` (`0x41`–`0x5A`) to `a`–`z` (`0x61`–`0x7A`).
Compare non-ASCII UTF-8 bytes decoded from valid Version 1 UTF-16LE
byte-for-byte, with no locale-dependent or Unicode case mapping. This exact
rule governs in-archive duplicate file-path checks, file-vs-directory collision
checks, repeated-subdirectory merging, VFS lookup, overlay shadowing, and
`0x2` tombstone matching.

In-archive validation and VFS resolution use ASCII-only case folding.
A future recursive host extractor targeting a case-insensitive or
Unicode-normalizing filesystem (such as Windows NTFS/FAT or macOS APFS/HFS+)
must check the whole archive tree for collisions using the target filesystem's
Unicode normalization (e.g., NFC/NFD) and Unicode case-folding rules.
Before creating any directories or publishing any files, reject any archive
where distinct normalized paths map to the same host path, including file vs.
file, file vs. directory, and distinct directory names that would merge
unintentionally. On Windows NTFS/FAT volumes with 8.3 short-name generation
enabled, the preflight must also reject any archive whose paths could collide
through generated Windows 8.3 short-name aliases, including collisions against
short names synthesized for longer sibling filenames or directories.

Full normalized paths are limited to 4,096 bytes per path and 16 MiB
cumulatively across the index. Reject case-folded duplicates of full normalized
file paths and any case-folded collision between a file entry's full normalized
path and a directory prefix in the same archive, including empty subdirectories
(for example, file `foo` collides with directory `foo/` even if empty, or with
the directory prefix of `foo/bar`). Repeated subdirectory entries under the
same parent, such as the two root-level `Characters` directories observed in
`Patch3.lot`, merge under the shared normalized prefix. The `depth <= 64` limit
still applies, and the index may contain at most 1,048,576 file and subdirectory
records combined, counted before merging.

## Entry payloads

| Flag | Meaning |
|---|---|
| `0x1` | Raw payload. Read `size` verbatim bytes at the absolute file `offset`. There is no block wrapper. |
| `0x2` | Tombstone. Hide the matching earlier VFS entry when mounting an overlay. |
| `0x4` | Special no-payload marker. |

Whenever `(entry_flags & 6u) != 0`, bits `0x2` and `0x4` take precedence
over bit `0x1` and the entry carries no payload. Version 1 omits `size` and
`offset` on the wire in this case. Version 0 retains both fields on the
wire, treats the entry as non-payload-bearing, and rejects payload reads.
If both `0x2` and `0x4` are set, the entry still carries no payload and
`0x2` still acts as a VFS tombstone, hiding matching earlier entries.

Only entries with `(entry_flags & 6u) == 0` are payload-bearing. Bit `0x1`
selects a raw verbatim payload. With bit 0 clear, `offset` locates a block
stream and `size` is the decoded length. Block codec 1 stores bytes, and codec 4 uses
LZO1X-1 with cross-block history. Codecs 2, 3, and other unrecognized values
are explicit unsupported errors.

After reading `entry.size` decoded bytes from a compressed entry, require
zero unconsumed decoded bytes in the final block and consume and require an
immediate `0x00` block-stream terminator within
`[entry.offset, next_distinct_offset)`.

Bink movies in `Stream.lot` illustrate raw entries. D-012 `Patch3.lot`
uses the standard Version 0 type-1/type-4 block-stream index. The observed
tiers start at `index_offset` with the type-1 raw block header `01 ff ff ff ff`.
See [D-012 overlay](d012-overlay.md).
