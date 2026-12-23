# World.lot formats (L1-08 / L1-09)

Clean-room verification covered all 55 levels and 2,491 archive entries with
zero failures. The inventory includes one `world.ini`, 55 `.lex` files, 2,050
`.rex` bundles (26,550 sprites, 5,191 palettes, 457 sounds), 110 walkability
files and 110 stripped point tables. Binary integers are little-endian.

## 1. Level table

`World/world.ini` is a line-oriented ASCII table with `#` comments and blank
lines skipped. The file limit is `TOD_WORLD_MAX_INI_BYTES = 262144`, and the row
limit is `TOD_WORLD_MAX_LEVELS = 128`. Each data row has eight comma-separated,
trimmed columns in this order.

| Column | Meaning and constraints |
| --- | --- |
| `level_name` | Internal level name |
| `level_dir` | Safe relative directory path |
| `lex_prefix` | Single safe filename stem without `/` |
| `fur_prefix` | Single safe filename stem without `/` |
| `music_path` | Safe relative path, optionally empty |
| `ambient_light` | Integer in `0..255` |
| `env_type` | Integer in `0..31` |
| `display_name` | Non-empty UTF-8/ASCII, up to 63 bytes, each byte at least `0x20` and different from `0x7f` |

Normalize backslashes to slashes and strip trailing slashes. Safe relative
paths reject leading `/`, `..` and `.` components, `//`, `:`, and control
bytes below `0x20` or equal to `0x7f`.

## 2. Named points and bounds

`<prefix>.stripped.sp` and `.stripped.mp` have a wire limit of
`TOD_WORLD_MAX_STRIPPED_BYTES = 65536`. A `u32 version` (0) and
`u32 point_count` (at most `TOD_WORLD_MAX_POINTS = 256`) precede that many
records. Each record contains `u8 name_len` (1–63), `name[name_len]` (ASCII
without control characters), and `i32 world_x, world_y`.

Exactly 48 bytes remain after the records (`pos + 48 == len`).

| Field | Order |
| --- | --- |
| `i32 px_bbox[4]` | `min_x, min_y, max_x, max_y` |
| `i32 uv_bbox[4]` | `min_u, max_u, min_v, max_v`, with each minimum at most its maximum |
| `u32 stats[4]` | Four statistics words |

## 3. Walkability

`<prefix>.walk.sp` and `.walk.mp` have a wire limit of
`TOD_WORLD_MAX_WALK_BYTES = 4 * 1024 * 1024`. The 12-byte header contains
`u32 version` (0), `u32 width`, and `u32 height`. Each dimension is in
`1..4096`, with at most 16,777,216 cells. From offset 12, one or more sub-blocks
of `[u8 chunk_len_minus_1][chunk_len bytes]` consume the file exactly
(`pos == len`).

Concatenate the sub-block payloads. The bitstream starts with a 3-bit
LSB-first header equal to 7, followed by LSB-first LZW codes of 9–12 bits.
Codes 0–255 are literals and dictionary entries begin at 256. The first
code after initialization or reset must be a literal. After each subsequent
decode, append `(old_code, first_byte)` at `next_code++`. The KwKwK case
(`code == next_code`) is valid when a previous code exists. Reject
`code > next_code` and premature EOF. Increase code width when
`next_code == (1u << code_width)` and `code_width < 12`. At
`next_code == 4096`, reset to `code_width = 9`, `next_code = 256`, and
`have_old = 0`.

Emit exactly `expected_bytes = ((size_t)width * height + 7) / 8` (at most
2 MiB). A final phrase that would emit any additional bytes yields
`TOD_WORLD_ERR_FORMAT`. The bitmap is continuous across rows. The nominal
`row_stride = (width + 7) / 8` describes a rounded row size. The byte and bit
for cell `(gx, gy)` are computed as follows.

```c
size_t bit = (size_t)gy * width + gx;
unsigned mask = 1u << (bit & 7u);
/* grid[bit >> 3] & mask is nonzero for a blocked cell. */
```

In the 55-level corpus, widths are multiples of 100 and byte-aligned. For
any byte-aligned width, `bit >> 3 == gy * (width / 8) + (gx >> 3)`.

Convert world pixels to walk-grid coordinates with these equations.

```text
u = floor_div32(px - 2 * py)
v = floor_div32(px + 2 * py)
origin_u = floor100(stripped.uv_bbox[0])
origin_v = ceil100(stripped.uv_bbox[3]) - (int32_t)walk.height
gx = u - origin_u
gy = v - origin_v
```

`floor_div32` rounds the quotient towards negative infinity. `floor100`
and `ceil100` round to the adjacent multiples of 100 in their respective
directions. Out-of-bounds cells are blocked.

## 4. Resource bundles

`<fur_prefix>(FUR).rex` and `<lex_prefix>(qx,qy).rex` have a wire limit of
`TOD_WORLD_MAX_REX_BYTES = 32 * 1024 * 1024`. A four-byte `IRES` magic and
`u32 entry_count` (at most `TOD_WORLD_MAX_REX_ENTRIES = 4096`) precede the
manifest. Each entry starts with a four-byte tag (`RGRA`, `RANI`, `RPLT`,
or `RSND`), `u8 name_len` (1–127), and a normalized safe relative name of
that length. Quad `RGRA` entries then carry `u32 meta[4]` in the order
`x_off, y_off, w, h` and `u32 payload_hdr_offset` (20 bytes total). All
other entries carry only the offset (4 bytes).

At `payload_hdr_offset >= manifest_end`, read the matching four-byte tag,
`u32 payload_size`, and `payload[payload_size]`. The entire record must
fit (`payload_hdr_offset + 8 + payload_size <= len`).

| Tag | Payload |
| --- | --- |
| `RPLT` | Raw 512-byte RGB565 table (256 `u16` entries) or an `SPR8v3.1` S8 with at least one palette |
| `RGRA`, `RANI` | `SPR8v3.1` with `u32le(pay + 8) == payload_size` |
| `RSND` | Starts with `RIFF` and contains at least 12 bytes |

Packers omit or append a trailing zero byte, producing odd payload sizes
on 2,439 sprites. They also omit `TOD_S8_FLAG_ALPHA_OP` on mode-0 feathered
tiles. `tod_world_rex_open_s8(entry, &s8)` normalizes odd sizes by trimming
a trailing zero byte or appending one zero pad byte and updates the S8 size
word. It sets `TOD_S8_FLAG_ALPHA_OP` when frame 0 uses mode 0 and validates
via `tod_s8_open` and `tod_s8_validate_all`. Release the independent S8
object with `tod_s8_free(s8)`. For `RPLT`,
`tod_world_rex_get_palette(entry, &pal)` decodes the 256 little-endian
RGB565 words of a raw palette into `pal.rgb565`, or opens a normalized S8
and reads its first palette.

## 5. Level scene and entity graph

`<lex_prefix>.lex` has a wire limit of
`TOD_WORLD_MAX_LEX_BYTES = 16 * 1024 * 1024` and a recursion depth limit of
16. The quotas are `TOD_WORLD_MAX_LEX_RES = 4096`,
`TOD_WORLD_MAX_LEX_SPRITES = 16384`, `TOD_WORLD_MAX_LEX_SPAWNS = 1024`,
`TOD_WORLD_MAX_LEX_PORTALS = 256`, and `TOD_WORLD_MAX_LEX_OCOLS = 16384`.

The `0x62`-byte header has `b[0] == 1 && b[1] == 1`, `i32 ref_w` at
`0x4e`, `i32 ref_h` at `0x52`, and `u32 rev` (4) at `0x5e`. Four
sections follow in order.

- `IRES` begins with `u32 res_count`. Each entry is
  `[tag(4)][u8 len][name]` plus `u32 w, h, frames` for `RANI`,
  `u32 w, h` for `RGRA`, or zero extra bytes for `RPLT` and `RSND`.
- `IGRL` begins with `u32 link_count` (at most 16,384), followed by
  `link_count * 8` bytes of `(u32 res_idx, u32 aux)` pairs.
- `IOBJ` begins with `u32 root_obj_count`, followed by the recursive
  tagged records below.
- `IGRD` contains `i32 bounds[4]`, `u32 cell_count` (at most 65,536),
  and `rem` bytes to exact EOF. For zero cells, `rem == 0`. Otherwise
  `rem == cell_count * 5` or `rem == cell_count * 6`.

`script_props` consists of `[u8 script_len][script][u32 kv_count]`,
`kv_count` pairs of `[u8 klen][k][u8 vlen][v]`, and
`[u8 name_len][name]`. The pair count is at most 64.

`ocol_list` starts with `u32 count` (at most 1,024). Each collision
record contains `OCOL`, `u32 nv` (1–1,024), `nv` vertices
`(i32 x, i32 y)`, and `u32 flags`.

| Tag | Fields after tag |
| --- | --- |
| `EGRA` | `i32 x, y`, `script_props`, `u16 flags`, `u32 res_idx < res_count`, raw `u32 pal_idx` (an IRES index or sentinel such as 0 or `0xffffffff`) |
| `EANI` | `i32 x, y`, `script_props`, `u16 flags`, `u32 res_idx < res_count`, `u32 speed_bits, pal_or_mode, extra` |
| `ELIT` | `i32 x, y`, `script_props`, `u32 radius, rgba` |
| `ESND` | `i32 x, y`, `script_props`, `u8 f0`, `u32 res_idx, min_d, max_d, vol`, `u8 flags[5]` |
| `ECHR` | `i32 x, y`, `script_props`, `u8 flags`, `[u8 id_len (1..63)][char_or_group_id]` |
| `EGRP`, `EMLT` | `script_props`, `u16 flags`, `u32 child_count` (at most 4,096), then that many children |
| `ESRT` | `script_props`, `u8 f0, f1, has_pivot` (0 or 1 for `has_pivot`), optional `i32 pivot_x, pivot_y` when set, `u32 child_count`, children, `ocol_list`, `u32 sort_verts` (at most 1,024), that many `(i32 x, i32 y)` vertices, `u8 sort_flag` |
| `ECOL` | `script_props`, `u8 f0, f1, has_pos` (0 or 1 for `has_pos`), optional `i32 x, y` when set, `u32 child_count`, children, `ocol_list` |

Children of `EMLT` at index greater than zero are alternate states
(`alt_state = true`). Initial rendering draws state 0 only.

`tod_world_lex_sprite.is_anim` is true for `EANI` and false for `EGRA`.
Inside an `ESRT`, `in_sortable` is true and `sort_y` comes from the
innermost enclosing `ESRT`. Use its `pivot_y` when present, its greatest
sort-vertex y otherwise, or the sprite's y when the node has neither.
Outside an `ESRT`, `in_sortable` is false and `sort_y` equals the sprite's y.

The reader emits a `tod_world_lex_portal` for each node whose script is
`TriggerStairs`, `TriggerLevelChange`, or `PortalGate`. Ancestor
`EGRP`, `EMLT`, `ESRT`, and `ECOL` nodes supply bindings for
`::ParentKey` references in child properties. Lookup starts at the
nearest active ancestor and proceeds outward within the depth limit of 16.
For example, `DestLevel = "::TheDestLevel"` can resolve to the ancestor's
`TheDestLevel = "Citadel1_Bedroom"`. Strip one pair of surrounding double
quotes from string values. Set `dest_level` from `DestLevel` with
`PORTALLEVEL` as fallback, `dest_point` from `DestPointName` with
`PORTALNAME` as fallback, and `portal_name` from `PORTALNAME`.
The record also stores the script, node name, and alternate-state flag.

Use the node's position or pivot for the portal coordinates when present.
Otherwise use the centroid of its own collision vertices if present, or
the first position in its subtree from a descendant entity, positioned
`ECOL` or `ESRT`, collision vertex, or sort vertex. Use `(0, 0)` when
the subtree contains no position.

### OPEN-019 resolution

`World.lot` uses hybrid modular isometric sprite composition. Levels place
individual `.S8` floors, walls, pillars, stairs, chests, shrines, and
portals at `EGRA` and `EANI` coordinates in the scene. The 32 indoor and
cave levels with standalone bundles use reusable tileset and furniture kits
in `(FUR).rex`. The 23 larger outdoor and cave maps use streamed spatial
`(qx,qy).rex` bundles. This representation supports both L6 procedural
approaches: synthetic room and corridor assembly from furniture kits, and
Endless Realm multi-floor quad chaining.

## C reader contract

`src/fmt/world.h` declares in-memory `*_open` readers and `*_load_vfs`
loaders for `tod_world_ini`, `tod_world_stripped`, `tod_world_walk`,
`tod_world_rex`, and `tod_world_lex`. VFS read failures for missing or
unreadable paths return `TOD_WORLD_ERR_IO`. An in-memory REX reader
borrows its input bytes and leaves `owned_data` null. The VFS REX loader
retains the input buffer in `owned_data`, which `tod_world_rex_free`
releases along with the entry table.

`tod_world_ini_find` and `tod_world_stripped_find` match level and point
names using ASCII case folding. `tod_world_rex_find` also treats slash
and backslash as equivalent. `tod_world_walk_world_to_cell` implements
the transform in §3. `tod_world_walk_blocked` queries grid coordinates
and `tod_world_walk_world_blocked` queries world pixels.

Errors leave all output structs and pointers unmodified. Release
dynamically allocated outputs with their corresponding `*_free` function
before reuse.
