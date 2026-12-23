# .LOT archive wire format

All multibyte fields are little-endian. Offsets are absolute byte offsets from
the start of the archive.

## 1. Container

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

The index begins with an unencrypted block stream. Compressed entry payloads
also use the block stream grammar. Raw entry payloads follow §4.

Both unencrypted and encrypted index block streams must stay strictly within
`[index_offset, index_offset + V)`, whose exclusive end is `filesize - 4`.
Index stream reads must never consume the trailer `V` or any bytes past
`filesize - 4`. A compressed entry block stream must stay strictly within
`[entry.offset, next_distinct_offset)`.
The stream must never consume bytes from a subsequent payload or the index.

## 2. XOR key and encrypted index transition

Version 1 archives with `archive_flags & 1` carry a `u32le key_obf` in the
unencrypted index header. Compute the key with unsigned 32-bit arithmetic.

```c
uint32_t S = (uint32_t)(filesize - 4u - V);
uint32_t initial_key = key_obf ^ (13u * S * S);
```

The plaintext envelope consists of `81 0f 0f`, the 16 stored header bytes
`[u32le 1][u32le 0xBEEFFACE][u32le archive_flags][u32le key_obf]`, and a
one-byte `0x00` block terminator at `index_offset + 19`. Consume that
terminator, then reopen the block stream at `index_offset + 20` with
`encrypted = 1, key = initial_key`. The root directory comes from this
encrypted stream. Every compressed entry payload in an encrypted archive
starts a fresh stream with `key = initial_key`.

The transition retains the index region's exclusive end at `index_offset + V`.
Both the plaintext envelope and the reopened encrypted stream must fit within
that region.

## 3. Block stream

Before reading any block header, count, or block body, verify that the entire
read fits within the stream's wire bounds in §1. The terminator is subject to
the same bounds.

1. Read a one-byte header `b`. If encrypted, apply
   `b ^= (uint8_t)(key & 0xFF)` and leave `key` unchanged. If the resulting
   `b == 0x00`, the stream ends cleanly.
2. If `(b & 0x80) != 0`, read a `u16le` count and zero-extend it to
   `uint32_t`. Otherwise read a `u32le` count. If encrypted, apply
   `count ^= key; key += 0x29384175u` with 32-bit wraparound. For a short
   count use `w = count & 0xFFFFu` and extract
   `decomp = (w & 0xFF) + 1`, `comp = (w >> 8) + 1`. For a long count use
   `v = count` and extract `decomp = (v & 0xFFFF) + 1`,
   `comp = (v >> 16) + 1`.
3. Read exactly `comp` wire bytes into a 4-byte-aligned buffer of
   `aligned_comp = (comp + 3u) & ~3u` bytes, zero-padding the tail. If
   encrypted, XOR each `u32le` word at byte offsets `0, 4, ... < aligned_comp`
   with `key` and advance `key += 0x29384175u` after each word. Pass only
   the first `comp` bytes to the selected codec.
4. Select `type = b & 0x7f`. Type 1 stores raw block bytes and requires
   `comp == decomp`. Type 4 decodes LZO1X-1 (§5). After the terminator check
   in step 1, any type other than 1 or 4, including 2 and 3, is an explicit
   unsupported codec error.

Every non-final block decodes a full 65,536-byte window. Only the final block
before the `0x00` terminator may decode fewer than 65,536 bytes. Thus
`block_idx * 65536` exactly matches the cumulative output byte count at the
start of each block, with a zero-based block index. Preserve cross-block
back-reference history up to distance `0xBFFF`.

Decode index block streams incrementally, without blindly buffering the full
archive or index. Cap total decoded index output at `64 MiB` across both
index streams combined, in addition to the directory and path limits in §4.
Cap each compressed entry stream at `64 MiB` of decoded output and require its
total decoded size to equal `entry.size`. Check the applicable output limit
before decoding each block. After reading `entry.size` decoded bytes, require
zero unconsumed decoded bytes in the final block and consume and require an
immediate `0x00` block-stream terminator within
`[entry.offset, next_distinct_offset)`.

### Wire examples

- The `Config.lot` index contains two verified type-4 blocks. Block 0 starts
  with `04 ff ff 91 5d` (`decomp = 65536`, `comp = 23954`). Block 1 starts
  with `04 23 5e a8 29` (`decomp = 24100`, `comp = 10665`). A `0x00`
  terminator follows (`V = 34630`). The blocks decode 89,636 bytes in total.
- `Config/default.cfg` at file offset 0 starts `04 39 0b cf 04 02 23 ...`
  and declares `decomp = 2874`, `comp = 1232`.
- `Config/options.cfg` at file offset 1238 starts `04 02 01 da 00 00 49 23 ...`
  and declares `decomp = 259`, `comp = 219`.
- `LoadSequence.lot` starts its index with `81 0f 0f`, a type-1 block
  storing the 16-byte header described in §2.

## 4. Decoded index

Read the first `u32le w0` from the unencrypted block stream.

| `w0` | Version | Remaining header |
|---|---|---|
| `0xBEEFFACE` | 0 (Variant A) | Implicit `archive_flags = 0`. The root directory follows the magic immediately, with no flags field. |
| `1` | 1 (Variant B) | Read and require `u32le 0xBEEFFACE`, then read `u32le archive_flags`. If bit 0 is clear, the root follows. If bit 0 is set, read `u32le key_obf` and switch streams as in §2. |

### Directory tree

After parsing the root directory tree, incremental index readers must verify
that no unconsumed decoded bytes remain in the current block. Consume and
require the immediate `0x00` block-stream terminator, XORing the wire byte
with `(uint8_t)key` when encrypted. Reject extra trailing blocks and a missing
terminator. The wire cursor after consuming the terminator must equal the
exclusive end `index_offset + V`, leaving zero trailing wire bytes in the
index region before the 4-byte `V` trailer.

Each directory, including the root at depth 0, starts with `u32le file_count`.
Read that many file records in version-specific field order.

- **Version 0** — ASCII name, `u32le size`, `u32le offset`,
  `u32le entry_flags`, `u32le extra_len`, then skip `extra_len` bytes.
- **Version 1** — UTF-16LE name, `u32le entry_flags`, then
  `u32le size` and `u32le offset` only if `(entry_flags & 6u) == 0`.
  Otherwise set both values to zero. Read `u32le extra_len` and skip
  `extra_len` bytes in either case.

Then read `u32le subdir_count`. For each subdirectory, read its name in
the version's encoding and recurse with
`depth + 1`. The maximum depth is 64.

Names start with a `u8` byte length. If the byte equals `0xFF`, read a
`u16le` byte length instead. Version 0 reads that many ASCII bytes.
Version 1 requires an even byte length and decodes half as many UTF-16LE
code units to UTF-8.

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

### Entry flags and payloads

| Flag | Meaning |
|---|---|
| `0x1` | Raw payload. Read `size` verbatim bytes at `offset`, with no block wrapper. Examples include Bink movies and the D-012 `Patch3.lot` payloads. |
| `0x2` | Deleted entry (tombstone). An overlay hides the matching earlier VFS entry. |
| `0x4` | Special no-payload marker. |

Whenever `(entry_flags & 6u) != 0`, bits `0x2` and `0x4` take precedence
over bit `0x1` and the entry carries no payload. Version 1 omits `size` and
`offset` on the wire in this case. Version 0 retains both fields on the
wire, treats the entry as non-payload-bearing, and rejects payload reads.
If both `0x2` and `0x4` are set, the entry still carries no payload and
`0x2` still acts as a VFS tombstone, hiding matching earlier entries.

Only entries with `(entry_flags & 6u) == 0` are payload-bearing. Bit `0x1`
selects a raw verbatim payload. With bit 0 clear, `offset` locates a block
stream and `size` is the decoded length.

D-012 `Patch3.lot` uses the
standard Version 0 type-1/type-4 block-stream index. The observed tiers
start at `index_offset` with the type-1 raw block header `01 ff ff ff ff`.
Cap each verbatim raw payload read at `256 MiB` and enforce the raw span bounds
in §1 before reading. Compressed entry streams must meet the decoded size
requirements in §3.
See [D-012 overlay](d012-overlay.md).

## 5. LZO1X-1 tokens (type 4)

Check bounds before every token read, copy, or write. All input reads,
including tokens, extension bytes, operands, and literals, must stay within
the first `comp` bytes. All output writes, including literal and match copies,
must stay below the exclusive `block_end = block_start + decomp`, with
`decomp <= 65,536`. Before copying a match, require
`1 <= dist <= available_history` and `dist <= 0xBFFF`. Available history is
the retained output preceding the match, and no match may reach before stream
output offset `0`. Reject any violation immediately, without waiting for EOF.

Distances refer backward into cumulative decoded output. Back-reference
history up to distance `0xBFFF` carries forward across block boundaries.
Copy matches byte by byte as `out[d] = out[d - dist]`, allowing overlap.
Each type-4 compressed block is an independent LZO1X-1 token stream. Reset
decoder token state at the start of every block to the `literal-or-match`
phase. For the first byte `c` of each type-4 block, if `c > 0x11`, emit
`n = c - 0x11` literal bytes (`1..238`) and enter `match` if `n < 4` or
`after-literal` if `n >= 4`. If `c <= 0x11`, process it in the regular
`literal-or-match` loop without consuming it specially.

Dispatch each token by phase:

- `literal-or-match`: For `c < 0x10`, emit a literal run and enter
  `after-literal`. Tokens `1..0x0F` emit `c + 3` literal bytes. A zero
  token emits `0xFF*z + n + 0x12` bytes, where `z` is the number of following
  zero bytes and `n` is the next nonzero byte. For `c >= 0x10`, dispatch
  directly to M2, M3, M4, or the END marker (canonically `11 00 00`) with zero
  intervening literals. This covers consecutive matches after `r == 0` and an initial
  `0x10` or `0x11` token.
- `match`: Entered after a match with `r > 0` trailing literals or a
  first-token literal run of `1..3` bytes. For `c >= 0x10`, dispatch to M2,
  M3, M4, or END. For `c < 0x10`, decode a mini match with `len = 2`,
  `dist = (c >> 2) + (b << 2) + 1`, and `r = c & 3`, where `b` is the next byte.
- `after-literal`: Entered after a literal run in `literal-or-match` or a
  first-token literal run of at least 4 bytes. For `c >= 0x10`, dispatch to
  M2, M3, M4, or END. For `c < 0x10`, decode a short match with `len = 3`,
  `dist = 0x801 + (c >> 2) + (b << 2)` (`2049..3072`), and `r = c & 3`,
  where `b` is the next byte.

M2, M3, and M4/END formulas:

- c >= 0x40: len = (c>>5)+1 (3..8); dist = ((c>>2)&7) + (b<<3) + 1 (b = next byte; dist 1..2048); r = c&3
- 0x20 <= c < 0x40: L = c&0x1F (if 0: extended L = 0xFF*z + n + 0x1F);
  len = L+2; u16le dx follows; dist = (dx>>2)+1 (1..16384); r = dx&3
- 0x10 <= c < 0x20: hi = (c&8) ? 0x4000 : 0; L = c&7 (if 0: extended L = 0xFF*z + n + 7);
  len = L+2; u16le dx. When `hi == 0 && (dx >> 2) == 0`, the token is the
  LZO1X-1 END marker iff `c == 0x11` (canonical sequence `11 00 00`).
  The unused low two operand bits `dx & 3` are ignored at EOF and emit no
  trailing literals. In this case, reject any `c != 0x11` (`L != 1`) as invalid.
  Otherwise, dist = 0x4000 + hi + (dx>>2) (0x4001..0xBFFF); r = dx&3.
  A token with `hi == 0x4000 && (dx >> 2) == 0` is a valid M4 match at
  distance `0x8000`.

After copying `len` match bytes and then `r` (`0..3`) trailing literal bytes,
enter `match` if `r > 0` or `literal-or-match` if `r == 0`.

Bytes after the codec END marker within the declared compressed span may
remain unused.

Every verified LZO1X-1 block across all nine base `.LOT` archives, including
both `Config.lot` index blocks, reaches exactly `pos == decomp` at the END
marker (canonically `11 00 00`) with the complete grammar above. This holds
for every LZO1X-1 index and payload block across the nine archives (12,054
entries). This supersedes the draft findings of an apparent END at 65,365
bytes in an index block declared as 65,536 bytes and a 1-byte
`Config/options.cfg` mismatch. Both were bugs in the incomplete prototype
decoder, before the three-phase token dispatch and `0x8000` M4 distance were
corrected. An END marker before or after `decomp` bytes of output is therefore
rejected as corrupt.

In the `Config/options.cfg` codec data at file offset 1243, `00 49`
introduces a 91-byte literal run. The following `e0 03` match copies
8 bytes at distance 25. Token `04` then introduces a 7-byte literal
run. Match `27 6a 00` copies 9 bytes at distance 27 and carries 2
trailing literal bytes. Match `2d 6c 00` copies 15 bytes at distance 28
with zero trailing literals.
