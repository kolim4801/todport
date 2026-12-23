# .XML.BIN binary XML format

All multibyte fields are little-endian. The reader normalizes strings to UTF-8. This clean-room specification covers wire framing, tree validation, and observed schema structure.

## 1. Outer container framing

An optional four-byte `u32le 0` prefix (`00 00 00 00`) selects UTF-16LE strings. Without the prefix, strings use single-byte ANSI (Windows-1252). A leading `0x00` with any nonzero byte at offsets `1..3` is invalid. `.XML.BIN` files do not begin with the ASCII literal `"XML.BIN"`.

The file contains an unencrypted LOT block stream immediately after the optional prefix. The stream supports block type `1` (store) and type `4` (LZO1X-1 with `0xBFFF` bytes of cross-block history). Each block packs `(decomp - 1)` and `(comp - 1)` into either a `0x80`-flagged `u16le` field (8-bit fields: `(comp - 1) << 8 | (decomp - 1)`) or an unflagged `u32le` field (16-bit fields: `(comp - 1) << 16 | (decomp - 1)`), with full block counts decoded incrementally as specified in [lot-codec.md §3](lot-codec.md). A single `0x00` terminates the stream at exact EOF, with zero trailing wire bytes. The stream must occupy at least `2` bytes after the optional prefix and decode to a non-empty payload.

The compiled quest files `Quests/Throne.US.seq.{client,mult,single,svr}.bin` also use the `00 00 00 00` prefix and LOT block-stream framing. Format probing (`tod_fmt_probe`) first preflights the LOT block-header chain in O(blocks) with zero decompression (`tod_lot_probe_block_stream`), rejecting generic unrecognized files without decompressing their payloads. Streams that pass preflight undergo incremental, block-by-block tree validation (`tod_xml_bin_validate` over `tod_lot_stream`), which fails fast in block 0 on non-XML streams such as these compiled quest files.

## 2. String encoding

A string starts with a `u8` byte count in `0..254`. The marker `0xFF` introduces a `u16le` byte count up to `65,534` (`0xFFFE`). The corpus contains no `0xFFFF` count, and the string length limit rejects it.

- UTF-16LE requires an even byte count. The reader decodes valid high and low surrogate pairs (`U+D800..U+DBFF` followed by `U+DC00..U+DFFF`) to UTF-8. It rejects lone surrogates, `U+0000`, `U+007F`, `U+0080..U+009F`, `U+FFFE`, `U+FFFF`, and C0 controls other than `\t` (`0x09`), `\n` (`0x0A`), and `\r` (`0x0D`).
- Windows-1252 maps `0x80..0x9F` through the CP1252 table (`0x80` maps to `U+20AC`) and rejects the five undefined bytes `0x81`, `0x8D`, `0x8F`, `0x90`, and `0x9D`. Bytes `0xA0..0xFF` map to `U+00A0..U+00FF`. The reader rejects NUL, `0x7F`, and C0 controls other than `\t`, `\n`, and `\r`.

String roles apply after decoding.

- `STR_ELEM_NAME` is non-empty. The first code point must match `[A-Za-z_:]` or be `>= 0x80`. Subsequent code points must match `[A-Za-z0-9_:\-\.]` or be `>= 0x80`.
- `STR_ATTR_KEY` is non-empty. Every code point must match `[A-Za-z0-9_:\-\.]` or be `>= 0x80`. D-012 `Patch3.lot:Config/Items/Generators/ItemDaimyo.xml.bin` contains a leading-digit key. Its `<Pass Number=1>` compiles to keys `"Number"` and `"1"`, both with empty values.
- `STR_VALUE` covers attribute values and text fragments, both of which may be empty (`""`). An element may contain text fragments and child elements together. The base corpus has 189 such nodes, including examples in `Config/Characters/DarkArcher.xml.bin`.

## 3. Binary tree grammar

Each node has the following fields in wire order.

| Field | Wire representation |
| --- | --- |
| `name` | `STR_ELEM_NAME` string |
| `attr_count` | `u32le`, followed by that many (`key: STR_ATTR_KEY`, `value: STR_VALUE`) pairs |
| `text_count` | `u32le`, followed by that many `text: STR_VALUE` strings |
| `has_next_sibling` | `u8` (`0` or `1`). If `1`, the inline `next_sibling` node subtree precedes `has_first_child`. |
| `has_first_child` | `u8` (`0` or `1`). If `1`, the inline `first_child` node subtree follows. |

Serialization is sibling-first, child-second. The sibling headers appear in sequence (`c0, c1, ..., c_{k-1}`), ending with the last sibling's `0x00` next-sibling flag. The child flags and any child subtrees then appear in reverse sibling order (`c_{k-1}` through `c0`). The root must have `has_next_sibling == 0`. A flag greater than `1` is invalid. When the root finishes, the reader requires `pos == dec_len`.

Use an explicit heap work stack bounded by `TOD_XML_BIN_MAX_NODES` to hold pending child fields. Keep the `TOD_XML_BIN_MAX_DEPTH` check separate from stack capacity and parse iteratively without C recursion. Observed sibling chains reach `431` nodes at a corpus maximum tree depth of `4`.

## 4. Bounds, quotas, and error handling

| Limit | Maximum |
| --- | --- |
| `TOD_XML_BIN_MAX_WIRE_BYTES` | 4 MiB (`4,194,304` bytes) |
| `TOD_XML_BIN_MAX_DECOMP_BYTES` | 8 MiB (`8,388,608` bytes) |
| `TOD_XML_BIN_MAX_NODES` | `65,536` |
| `TOD_XML_BIN_MAX_DEPTH` | `64`. Depths `0..64` are valid. Depth `65` is rejected. |
| `TOD_XML_BIN_MAX_ATTRS` | `262,144` total, `1,024` per node |
| `TOD_XML_BIN_MAX_TEXTS` | `131,072` total, `1,024` per node |
| `TOD_XML_BIN_MAX_STRING_BYTES` | `65,534` |
| `TOD_XML_BIN_MAX_UTF8_BYTES` | 16 MiB (`16,777,216` bytes), including NUL terminators |

The reader fails closed. `tod_xml_bin_status` reports `TOD_XML_BIN_ERR_ARG` for invalid API arguments, `TOD_XML_BIN_ERR_FORMAT` for invalid outer framing, malformed binary tree structure (e.g., invalid sibling/child flags, root sibling, truncated string/node fields, trailing bytes), or invalid XML element-name/attribute-key role syntax, `TOD_XML_BIN_ERR_UNSUPPORTED_CODEC` for an unsupported LOT block codec, `TOD_XML_BIN_ERR_CORRUPT_DATA` for a corrupt LOT block stream or LZO1X-1 payload data, `TOD_XML_BIN_ERR_ENCODING` for an invalid CP1252 byte, invalid/odd UTF-16LE or a lone surrogate, or a disallowed control/NUL/noncharacter code point, `TOD_XML_BIN_ERR_LIMIT` for an exceeded size, quota, or nesting-depth limit, `TOD_XML_BIN_ERR_NOMEM` for allocation failure, and `TOD_XML_BIN_ERR_VFS` for virtual filesystem read failure.

## 5. Verified corpus census and OPEN-008 schema family inventory

Verified across **6,243 files (0 failures)**. `Config.lot` contains `1,213` ANSI files paired 1:1 with plaintext `.xml` files. `LoadSequence.lot` contains `1` UTF-16LE file, and `Patch2.lot` contains `1,213`. Aklimovich v1.8 `Patch3.lot` contains `1,272` UTF-16LE files per difficulty (Easy, Medium, and Hard).

The largest file, `Patch3.lot:Config/Items/Component.xml.bin`, occupies `104,837` wire bytes and decodes to `104,822` bytes across `2` blocks. Observed maxima are `1,827` nodes, depth `4`, a sibling chain of `431`, `4` attributes per node, and `1` text fragment per node. The longest string occupies `264` bytes in UTF-16LE `Config/Strings/WONErrors.xml.bin`, using the `0xFF` + `u16le` length form.

The Patch3 column gives counts per difficulty. The last column lists depth-1 child tags unless it labels root attributes explicitly.

| Directory | Root tag | Config/LoadSeq | Patch2 | Patch3 | Max nodes / depth | Key root attrs & depth-1 child tags |
| --- | --- | ---: | ---: | ---: | ---: | --- |
| `Config/Characters` | `<Character>` | 924 | 924 | 981 | 62 / 4 | Root attrs `Name, Type`. Children `Stats, Attack, Animations, AI, Misc, Weapons`. |
| `Config/Characters/Defaults` | `<Character>` | 2 | 2 | 2 | 77 / 3 | Root attrs `Name, Type`. Children `Stats, Attack, Animations, Misc, AI, Weapons`. |
| `Config/Characters/AI` | `<AIFile>` | 3 | 3 | 3 | 51 / 2 | `AI` |
| `Config/Characters/AI/Defaults` | `<AIFile>` | 1 | 1 | 1 | 28 / 2 | `AI` |
| `Config/Characters/AlterStats` | `<AlterStatFile>` | 7 | 7 | 7 | 56 / 2 | `AlterAction, AlterStatOptions` |
| `Config/Characters/Groups` | `<File>` | 5 | 5 | 5 | 1034 / 2 | `Group, LevelGroup, StyleLevel` |
| `Config/Game` | `<DifficultyMultipliers>` | 0 | 0 | 1 | 17 / 2 | `Stat` (Aklimovich v1.8) |
| `Config/Interfaces` | `<Interface>` | 38 | 38 | 38 | 505 / 3 | `Name, Graphic, ProgressBar, Button, Label, Sound, Group, TextChat, Entry, TextFlow, String, CharFace, Alpha, TextColumns, Slider, Tab, CheckButton, CharButton, TextWindow, CharInfo, GraphicDrag` |
| `Config/Items` | `<ItemFile>` | 27 | 27 | 28 | 1827 / 3 | `Item` (Patch3 adds `OneOfAKind.xml.bin`) |
| `Config/Items` | `<ItemDefaults>` | 1 | 1 | 1 | 116 / 3 | `Descriptor, TimeFormat, Categories, ToolTip` |
| `Config/Items` | `<ItemMasterList>` | 1 | 1 | 1 | 432 / 1 | `Style` |
| `Config/Items/Generators` | `<ItemGenerator>` | 44 | 44 | 44 | 10 / 2 | Root attrs `Name, Base`. Children `General, Pass, SpecificItems`. |
| `Config/Items/Generators` | `<ItemGeneratorFile>` | 41 | 41 | 41 | 335 / 3 | `ItemGenerator` |
| `Config/Items/Generators/Default` | `<ItemGenerator>` | 2 | 2 | 2 | 73 / 2 | Root attr `Name`. Children `General, Pass, Category, Components`. |
| `Config/Items/Generators/Default` | `<ItemGeneratorFile>` | 1 | 1 | 1 | 43 / 3 | `ItemGenerator` |
| `Config/Spells` | `<Spell>` | 104 | 104 | 104 | 67 / 4 | `Graphics, Sounds, DisplayName, Desc, MaxLevel, BonusWeaponSkill, LevelRequirements, Boost, ManaCost, Speed`. Spell effects `BallWithTail, BonusDamage, Curse, Freeze, Guardian, HomingBall, Kanji, MultipleBall, Resist, Ring, Shield, Spear, SpikeWall, Wave, Spiral, Wall, Heal, KiShield, Leech, Lightning, Ball, Reflection, Terror`. |
| `Config/Spells` | `<CharacterScriptAssetsTable>` | 1 | 1 | 1 | 90 / 1 | `Graphic, Palette, Sound` |
| `Config/Spells` | `<Spells>` | 1 | 1 | 1 | 39 / 2 | `ToolTip` |
| `Config/Strings` | `<StringTable>` | 1 | 1 | 1 | 81 / 1 | Localized UI, class, clan, and service string keys |
| `Config/Strings` | `<File>` | 1 | 1 | 1 | 754 / 2 | `String` (`WONErrors.xml.bin`) |
| `Config/Warlord` | `<SamuraiNames>` | 1 | 1 | 1 | 89 / 3 | `WARLORD_MORI, WARLORD_ODA, WARLORD_TOKUGAWA, WARLORD_TOYOTOMI` |
| `Config/Warlord` | `<TeleportPortalGates>` | 1 | 1 | 1 | 291 / 3 | `Warlord, PortalGate` |
| `Config/Warlord` | `<Warlord>` | 6 | 6 | 6 | 37 / 2 | `SpawnX, SpawnY, SpawnLevel, ShrineLevel, GateLevel, GateIdentifier, Level, Color` |
| `LoadSequence` | `<LoadSequenceStrings>` | 1 | 0 | 0 | 3 / 1 | `Title, CD` |
