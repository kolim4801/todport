# L1-07 S8 animation metadata

Clean-room observations cover 924 character definitions and the `Base.lot`,
`Characters.lot`, and `Samurai.lot` archives.

## Character schema and defaults

`Config/Characters/Defaults/DefaultPC.xml.bin`,
`Config/Characters/Defaults/DefaultNPC.xml.bin`, and
`Config/Characters/<Id>.xml.bin` use a root `<Character Name="..." Type="Samurai|NPC">`
with an optional `<Animations>` child. The `Name` attribute must be non-empty
and at most 63 bytes. A name of 64 bytes or more returns `TOD_S8_ANIM_ERR_LIMIT`.
Omitted values default to 8 directions,
melee attack frame 7, ranged attack frame 7, spell cast frame 7, a directory
matching the character name, and an empty palette reference (embedded S8 palette 0).
The name is validated as a relative directory path only when `<Directory>` is omitted.

| Action | Default animation directory | `delay_milli` |
| --- | --- | ---: |
| `Attack` | `ANIM_Attack` | 0 |
| `Death` | `ANIM_Death` | 1000 |
| `Hit` | `ANIM_Hit` | 0 |
| `Neutral` | `ANIM_Neutral` | 3000 for Samurai, 0 for NPC |
| `Run` | `ANIM_Run` | 0 |
| `Spell` | `ANIM_Special` for Samurai, `ANIM_Attack` for NPC | 0 |

Children of `<Animations>` override these defaults. Path normalization
converts backslashes to `/`. It strips a trailing `/` from directory and
sound fields and preserves a single trailing `/` in palette fields, so a
palette reference ending in `.s8/` remains a directory reference.
It rejects empty segments (`//`), `.` and `..` segments, a
leading `/`, colons, and ASCII control characters (bytes below `0x20` and
`0x7f`). Each metadata child listed below accepts at most one text fragment
and rejects child elements with `TOD_S8_ANIM_ERR_FORMAT`.

- `<Directory>` is a non-empty relative folder under `Characters/` of at most
  63 bytes.
- `<Palette>` is an optional external palette path or directory, up to 127 bytes.
  A reference ending in `.s8` without a trailing separator is matched
  case-insensitively in the VFS, including the extension. Otherwise, add a trailing
  `/` if absent and select the first direct `.s8` child in VFS enumeration order.
  Decode the selected S8 with `tod_s8_palette_get(..., 0, out_pal)`.
- `<Directions>` is an integer from 1 to 16 and supplies the direction count for
  slots that omit `Dirs`.
- `<MeleeAttackFrame>`, `<RangedAttackFrame>`, and `<SpellCastFrame>` are unsigned
  integers from 0 to 65535.
- `<Anim Type="..." [Dirs="1..16"] [Delay="<decimal>"] [Shadow="0|1"] [Palette="..."] [Sound="..."]>ANIM_*</Anim>`
  updates the action slot by case-insensitive `Type` or appends a slot up to
  `TOD_CHAR_ANIM_MAX_SLOTS` (24). Updating an existing slot preserves fields
  whose corresponding attributes are omitted. The text must be a single
  directory segment with a case-insensitive `ANIM_` prefix and a non-empty
  suffix. After stripping a trailing slash, no path separators may remain.
  `Delay` parses a non-negative
  ASCII decimal (`dd[.f[f[f]]]`) to integer millisecond precision by multiplying
  by 1000. The parser accepts up to three fractional digits and returns
  `TOD_S8_ANIM_ERR_FORMAT` for additional digits or empty `<Anim>` text.
  The maximum `delay_milli` is 3600000.

## Clip layout

The effective count is `slot.dirs ? slot.dirs : spec.directions`.
`tod_s8_anim_clip_layout(total_frames, effective_dirs, &frames_per_dir)` requires
`1 <= effective_dirs <= 16`, `total_frames >= effective_dirs`, and
`total_frames % effective_dirs == 0`. It sets `frames_per_dir` to
`total_frames / effective_dirs`.

The frame index is `dir_or_variant * frames_per_dir + step`, where
`0 <= dir_or_variant < effective_dirs` and `0 <= step < frames_per_dir`.
The same partition rule applies to death variants and non-directional sequences.
`EvilWizard` has 90 death frames with `Dirs="3"` (3 × 30), `WingedSerpent` has
60 with `Dirs="2"` (2 × 30), and `DarkWarlord` has 209 with `Dirs="1"`.
There were zero layout mismatches across 923 concrete character definitions.

Four-digit filename suffixes such as those in `sfN0000.s8`, `sfN0004.s8`, and
`sfN0012.s8` are 3ds Max batch-export start frames. Runtime resolution scans the
`ANIM_<Action>/` VFS directory for the first direct `.s8` child whose basename
does not start with `PAL_` (case-insensitive).

## Compass ordering and integer quantisation

The actor compass (`tod_anim_dir8`) runs clockwise from South in screen coordinates.

| Index | Direction | `(dx, dy)` |
| ---: | --- | --- |
| 0 | S | `(0, +1)` |
| 1 | SW | `(-1, +1)` |
| 2 | W | `(-1, 0)` |
| 3 | NW | `(-1, -1)` |
| 4 | N | `(0, -1)` |
| 5 | NE | `(+1, -1)` |
| 6 | E | `(+1, 0)` |
| 7 | SE | `(+1, +1)` |

The diagonal octant test uses `10000 * minor >= 4142 * major`, with `minor`
and `major` the smaller and larger absolute delta magnitudes.
The threshold approximates `tan(22.5°)` as 0.4142. A zero delta returns
`fallback_dir & 7u`.

The projectile compass runs clockwise from North. The 16-frame
`Spells/Arrow/ANIM_Arrow/01arrow0000.s8` uses `0=N (0,-1)`, `4=E (+1,0)`,
`8=S (0,+1)`, and `12=W (-1,0)`. A zero delta returns `fallback_dir & 15u`.
`tod_anim_dir16_from_screen_delta` partitions each quadrant using the integer
thresholds `10000 * minor < 1989 * major` and `10000 * minor < 6682 * major`
(`tan(11.25°)` and `tan(33.75°)`), clockwise from `0=N`.

## World pivot and Samurai equipment lookup

World actor and effect frames use a 640 × 480 virtual canvas. The ground or
origin pivot is `(canvas_width / 2, canvas_height / 2)`, which is `(320, 240)`.
The screen draw top-left is `(anchor_x + offset_x - canvas_width / 2,
anchor_y + offset_y - canvas_height / 2)`.

Samurai armor directories are `Armor0` (light), `Armor1` (medium), and
`Armor2` (heavy). Weapon slots depend on the directory family.

| Samurai directories, including their `Dark*` variants | 0 | 1 | 2 | 3 |
| --- | --- | --- | --- | --- |
| `Archer`, `Ninja`, `Wizard` | Sword | Throwing | Bow | Unarmed |
| `Leader` | Sword | Polearm | Bow | Unarmed |
| `Swordsman` | Sword | DualSword | Bow | Unarmed |
| `Berserker`, `Brick` | Sword | DualSword | Polearm | Unarmed |

For Samurai, VFS lookup tries these directories in order, selecting the first
direct `.s8` child whose basename does not start with `PAL_` (case-insensitive).

1. `Characters/<Directory>/Armor<armor_tier>/Weapon<weapon_slot>/<AnimDir>/`
2. `Characters/<Directory>/Armor0/Weapon<weapon_slot>/<AnimDir>/` when
   `armor_tier > 0`, covering `Dark*` styles that only have `Armor0`.
3. `Characters/<Directory>/Armor<armor_tier>/Weapon0/<AnimDir>/` when `weapon_slot > 0`.
4. `Characters/<Directory>/Armor0/Weapon0/<AnimDir>/` when both `armor_tier > 0` and `weapon_slot > 0`.
5. `Characters/<Directory>/Weapon<weapon_slot>/<AnimDir>/`
6. `Characters/<Directory>/Weapon0/<AnimDir>/` when `weapon_slot > 0`.
7. `Characters/<Directory>/<AnimDir>/`

For NPCs, lookup tries entries 5–7 first and then entries 1–4 with the same
conditions. The armor fallbacks cover NPCs such as `BerserkerNPC` and
`DarkArcher` that reference Samurai directories.

`Config/default.cfg` sets `FrameRate = 18` and `DefaultFrameRate = 18`.
The final simulation tick rate is tracked under `OPEN-018` pending P-01 verification.
