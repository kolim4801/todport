# todport

todport v1.0.1 is a Stable maintenance and parity fix release building on v1.0.0's 60 audited rounds: 20 original parity rounds, 20 smoothness rounds, and 20 zero-compromise performance rounds.

todport - open source (GPL-3.0-or-later) native Linux/Windows/macOS engine for Throne of Darkness (2001). It is a clean-room C11 and SDL2 reimplementation that runs against your own game files. See the [project website](https://goodoldgames.dev/en/page/throne-of-darkness).

## Features

- Original visual and gameplay parity work, with an 800×600 default and `sharp`, `linear`, `sharp2x`, and `crt` display modes.
- 60 FPS rendering with sub-tick motion interpolation over the deterministic 30 Hz simulation and a live `F8` Classic (2001) ↔ Enhanced Visual Remaster toggle (`--classic`, `video.enhanced=1`). Enhanced visuals include per-zone chiaroscuro lighting, a filmic S-curve LUT, volumetric torch and spell glow halos, soft-sprite glowing particle orbs and living lantern embers, 3-layer glowing lightning bolts, atmospheric zone motes, stronger AO contact shadows, and 3-pass HUD-aware GPU bloom.
- Built-in pure-C11 Bink 1 (`BIKb`–`BIKi`) video and RDFT/DCT audio decoding, without an external `ffmpeg` dependency.
- Shared-screen local co-op for up to four players, controller support, on-screen gamepad and co-op prompts, and touch for menus.
- Five-element magic, 24 retail spells, seven-samurai roster, town services, companion tactics, and 12 strategic quests.
- Native audio with original music and sound effects, environmental reverb, and spatial attenuation.
- In-game Options & Save Slots menu (`O`, `Esc`, or gamepad Start) with live display, audio, and prompt controls and five numbered save slots.
- Optional hash-verified Aklimovich v1.8 difficulty overlay and procedural endgame.
- Autosave and `--continue` to resume; `--load` takes precedence.
- Installers for Linux, Windows, and macOS, with offline all-mods and light variants.
- Monster elemental spellcasting, poison and five-element resistances, Antidote and Restorative potions, elemental arrows and throwing knives, breakable barrels and loot chests, and Blacksmith component socketing.
- Priest shrine blessings and Shogun frame art, Personal Samurai Quests, a Click Entertainment Credits viewer, and a Game Over / Clan Defeated overlay.
- Original context cursors, Commander rings, spell button icons, class banners and ground item flippies; floating combat numbers, hover tooltips, ground labels, and the `DarkInterface` Citadel HUD skin.
- Smooth play with async MP3 decoding and 250 ms crossfades, an O(1) SFX cache, a 60+ FPS cursor, continuous steering, 4-tick input buffering, camera damping, 150 ms zone fade-in, optional Auto-Loot, async autosaves, hybrid frame pacing and smart spell aim.
- Inventory comparisons and shortcuts, gamepad rumble, directional auto-target and hotplug toasts, focus-loss pause and mute, smooth HP/Ki orbs, cutaway hysteresis, modal scroll-wheel support, rich save-slot metadata, and Bink immediate first-frame display and A/V drift resync.
- Performance work includes S8 per-row opaque-span culling, an expanded frame cache, cached static background classification and incremental edge-strip scrolling, zero-malloc Y-broadphase topological sorting, and `SDL_LockTexture` streaming uploads.
- ARM64 NEON and x86_64 SSE2 acceleration for sprite blitting, 3-pass separable bloom, LUT and SIMD volumetric halos, aligned-band lighting and Bink 1 YUV-to-RGBA conversion; zero-malloc generation-stamped pathfinding, spatial bounding-box checks and reverb silence-skip.

## Download

Download a package from [GitHub Releases](../../releases). You must supply your own GOG copy of Throne of Darkness 1.2.18.

- **Linux x86_64 and aarch64:** `todport-VERSION-linux-ARCH-all-mods.run` or `todport-VERSION-linux-ARCH-light.run`.
- **Windows 64-bit:** `todport-VERSION-win64-all-mods-setup.exe` or the light `todport-VERSION-win64-setup.exe`; portable ZIPs are also available.
- **macOS Apple Silicon:** `todport-VERSION-macos-arm64-all-mods.dmg` or the light `todport-VERSION-macos-arm64.dmg`.

All-mods packages work offline and include Aklimovich 1.8. They also bundle Throne Patch 1.3.2 beta as an archive under `mods/extras/`; the engine does not use it. Light packages contain no mods.

## Install

**Linux:** Run the x86_64 all-mods graphical installer, for example:

```sh
sh todport-*-linux-x86_64-all-mods.run
```

For a noninteractive command-line installation:

```sh
sh todport-*-linux-x86_64-all-mods.run --cli --auto --yes --game DIR
```

Replace `DIR` with your game installation directory. The default destination is `~/.local/share/todport`; launch the installed game with `~/.local/share/todport/todport.sh`. F8 toggles visuals, F11 toggles fullscreen, Shift+F11 cycles display modes, and F12 saves a screenshot.

**Windows:** Run the NSIS installer. Its wizard automatically detects the GOG folder and lets you choose display mode, difficulty, fullscreen, and co-op. It plays the GOG folder in place and never modifies it. For silent installation, use `/S` with `/GOGDIR=`, `/DISPLAY=`, `/DIFFICULTY=`, `/FULLSCREEN=`, and `/COOP=` as needed. Alternatively, extract a portable ZIP.

**macOS:** Open the DMG and drag the app to Applications. On first launch, right-click the app and choose **Open**: it is ad-hoc signed and not notarized. The setup GUI copies the game files into `~/Library/Application Support/Throne of Darkness`.

## Watch the Showcase

- **[Night & Day Visual Remaster Deep Dive (4 Zones · Classic 2001 vs Enhanced · F8 Toggle)](https://youtu.be/NCycxBV6ELs)**
- **[9:16 Visual Remaster Short (4 Zones Side-by-Side)](https://youtube.com/shorts/RbUjDt57O5Q)**
- **[Full Deep Dive — Open Source, 1-Click Installers, CRT Mode & Offline Mods](https://youtu.be/8Ud3rssVknw)**
- **[9:16 Companion Short — Open Source & 1-Click Installer](https://youtube.com/shorts/Lgrer-2uQ6w)**
- **[Visual Parity Deep Dive (4-Player Co-op · Aklimovich v1.8 · Endgame)](https://youtu.be/2HJrt_1_Q-Y)**
- **[9:16 Visual Parity Short](https://youtube.com/shorts/BZviozkIb7Q)**

## Lowest Native 2001 Resolution by Default (`800×600`)

Out of the box, `todport` now launches at the original game's lowest native resolution — **`800×600`** (`TOD_DEFAULT_WIDTH=800`, `TOD_DEFAULT_HEIGHT=600`) — so the native 2001 S8/XML HUD panels, bezels, fonts, and bitmap scaling render crisply at 1:1 fidelity with zero custom UI stretch.

- Override at launch with `--width N --height N` (clamped to `320..4096`)
- Or configure persistently in `settings.ini` (`video.width` and `video.height`)

## Authentic 2001 Visual & Gameplay Parity

Verified side-by-side against `Throne.exe` in its native environment:

- **Isometric `ESRT` Wall & Pillar Sorting**: topological occlusion ordering (`>= 6` depth precedence) keeps pillars, doorways, and characters cleanly sorted across overlapping tiles.
- **Semi-Transparent Cutaway Walls (`alpha = 132`)**: when the active samurai or a companion walks behind an opaque wall pixel, occluding wall tiles fade cleanly so your party stays visible.
- **1:1 `.walk.sp` & Multi-State `EMLT` Obstacle Collision**: reads the original walkmaps alongside dynamic `EMLT` `OCOL` doors and barricades (`emlt_state` / `emlt_opened[8]`) with smooth `2:1` isometric diagonal wall sliding.
- **Top-Left Full-Color Automap (`M`)**: authentic `(2, 2)` top-left `Map.map` minimap overlay with `000 - Team.s8` gold active-samurai and orange companion pins.
- **Original S8 / XML Interface Chrome**: 7-samurai portrait strip, corner bezels, stone action bar & Ki orbs, `EnemyLifeBar`, floating bottom-left **`Q`** Quest Log button, animated metallic gauntlet cursor, proportional S8 serif fonts, warm candlelight lighting, diagonal shadows, `10×4` inventory icons, and simultaneous side-by-side **Character Stats (`Tab`)** + **Inventory (`I`)** windows.
- **Five-Element Magic & 24 Spells**: Fire, Water, Earth, Lightning, and Dark spells with burn, freeze, shock, terror, shields, reflection, and haste. Open the Spellbook with `K`, cast with `E` or right-click, and use a Ki potion with `J`.
- **Seven-Samurai Roster & Town Services**: four deployed heroes and three Shrine reserves (Berserker, Brick, Ninja). Daimyo (`Y`) swaps and revives; Blacksmith (`B`) repairs, forges, customizes, and sells; Priest (`N`) heals, provides potions, accepts offerings, and revives. Services have original voiced greetings and combat, dungeon, and Hardcore guards.
- **Companion Tactics & Boss AI**: `Tactics.xml.bin` supports Aggressive, Neutral, Defensive, and Hold stances and Wedge, Line, Box, and Spread formations. Companions route around walls, kite at range, auto-cast as Wizards, and retreat when injured; bosses have multiple phases. Open Tactics with `T` and cycle formations with `F`.
- **12 Open-World Strategic Quests**: non-sequential `SQ01`–`SQ12` lead through Dark Warlord Zanshin and NG+ unlock. The `.seq` dialogue parser supports voiced `Quests/Vocals` playback; `Q` opens the Quest Log.
- **Equipment & Stats**: six paperdoll slots (Weapon, Head, Body, Arms, Legs, Amulet), durability wear and repair, and STR/DEX/level requirements. Allocate five points per level to STR, DEX, VIT, CHA, and KI with `[+]` or `1`–`5` in Stats, subject to XML class caps.
- **Start Screen & Cinematics**: original `Interface/StartScreen` art and `Music/MenuLoop.mp3`; the built-in pure-C11 Bink 1 (`BIKb`–`BIKi`) video and RDFT/DCT audio decoder plays cinematics without external `ffmpeg`. It works natively on Linux x86_64/aarch64, Windows 64-bit, and macOS Apple Silicon and has been verified across all 19/19 retail `.bik` cinematics.
- **Original Save Import**: `--import-orig-save PATH` imports verified text/INI and binary hero, clan/gold, quest/campaign, and world/door records into native `.todsav` files, with line/offset validation and diagnostics. Absent optional sections are reported as unmapped; unknown INI sections, unknown TLV tags, or validation errors fail cleanly without mutating game state.

## 1–4 Player Local Couch Co-op

Launch with `--coop 1..4` for local-only shared-screen co-op for up to four players. Camera ownership can hand off and succeed to another player, while a screen-boundary guard keeps every hero inside the shared view.

Gamepad and co-op control prompts can be set to `auto`, `on`, or `off` through the Options menu or `ui.prompts`. Press `F1` for help.

## Native Audio and Options

The native audio engine plays original MP3 level music, ambient zone audio, and WAV/MP3 sound effects from the game archives. Its pure-C11 stereo Schroeder/Freeverb comb-and-allpass SFX bus provides Stone Hall, Cavern, Outdoor, Dark Sanctum, and Off presets, automatically selected by level or configured live in Options and `audio.reverb`; music stays clean. It also provides 2D distance attenuation and a smooth soft master limiter, with no extra shared libraries beyond `libSDL2` and `libc`. Open Options & Save Slots with `O`, `Esc`, or gamepad Start to change display mode, fullscreen, VSync, audio volumes, mute, and prompt mode live. The five numbered slots use `todport_slot1.todsav` through `todport_slot5.todsav` and preserve Hardcore, Profile, and Vault invariants.

## Opt-In Hash-Verified Aklimovich v1.8 Runtime Overlay

Use `--mod-dir PATH` with `--difficulty base|easy|medium|hard` to load the extracted Aklimovich `D1 v1.8` balance and difficulty tiers in memory without modifying your retail or GOG archives. Overlay files must pass cryptographic hash verification before mounting.

## Procedural Endgame (`--endgame`) & Hardcore Fallen Ledger (`--hardcore`)

Enable `--endgame` for replayable ARPG dungeon loops layered cleanly over the clean-room engine:

- **Seeded Rifts & Terrorized Zones**: deterministic world seeds (`--endgame-seed N`, starting `--depth N`), escalating Shrine modifiers, Champion/Boss packs, Mastery Ranks, and a 42-level Endless Crypt.
- **Hardcore Mode (`--hardcore`)**: opt-in permadeath tracked in a persistent **Fallen Ledger** inside `--profile-dir PATH`.
- **32-Slot Shared Clan Vault (`V`)**: persistent cross-clan stash with crash-safe transfer transactions.

## The Horadric Cube (`C` / Cube Altar)

In `--endgame` mode, the **Horadric Cube** is an opt-in Diablo II-inspired transmutation altar accessed at any time by pressing **`C`** or by interacting (`U` / `Enter`) with a **Cube Altar** prop on the dungeon floor. It lets your clan transmute surplus Components into higher-grade relics, reforge gear into stronger rarity tiers, craft deeper rift Waystones, and unlock the secret Uber Lair.

### All 4 Horadric Cube Formulas

| Hotkey | Formula | Required Ingredients | Result & Exact Effect |
| :--- | :--- | :--- | :--- |
| **`1`** | **Upgrade Components** | `3 × Component` | Keeps slot 1 and consumes the other 2 Components -> transforms slot 1 into **`Radiant Demon Core`** (`Upgraded` tag, `+4` bonus damage, `+2` potency, `+25` value). |
| **`2`** | **Reforge Gear** | `1 × Gear` *(Katana, Bow, or Armor, up to Unique)* + `1 × Component` | Consumes the Component -> upgrades Gear by **`+4` to `+10`** (`bonus_arm` for Armor, `bonus_dmg` for Weapons), promotes rarity by **`+1` tier** (up to `Unique`), and marks it **`Reforged`**. |
| **`3`** | **Craft Waystone** | `3 × Waystone` | Keeps slot 1 and consumes the other 2 Waystones -> creates **`Abyssal Waystone`** (`waystone_depth +2`). |
| **`4`** | **Open Uber Lair** | `3 × Uber Fragment` | Consumes all 3 Uber Fragments -> opens the secret **Uber Lair** entrance portal (when not already open). |

## Holy Grail Codex (`X`) — All 24 Named Items

Press **`X`** (or **`Q`** when `--endgame` is enabled) to track every named drop across your profile:

| Category | Count | Exact Named Items |
| :--- | :---: | :--- |
| **Katanas** | 8 | `Masamune Soulblade`, `Muramasa Bloodedge`, `Kusanagi Stormbrand`, `Honjo Masamune`, `Dojikiri Yasutsuna`, `Onimaru Demonfang`, `Mikazuki Munechika`, `Juzumaru Tsunetsugu` |
| **Bows** | 4 | `Hachiman Greatbow`, `Yoichi Crescent Bow`, `Raiden Thunderbow`, `Amaterasu Sunbow` |
| **Armors** | 6 | `Kurogane O-Yoroi`, `Takeda Shogun Plate`, `Oda Demonsteel Mail`, `Uesugi Frostguard`, `Dragonscale Kabuto`, `Eclipse Shadowweave` |
| **Components** | 6 | `Jade Soul Shard`, `Crimson Oni Horn`, `Tempest Thunderstone`, `Sunfire Amber`, `Lotus Moonstone`, `Void Obsidian Core` |

## Controls

| Key / Input | Action |
| :--- | :--- |
| **Left Click / `U` / `Enter`** | Move, attack, interact with doors / shrines / altars / portals; hold left click for continuous steering |
| **`1` – `4` (or up to `7` in world)** | Select active samurai (solo) · Select portal / Vault slot / Cube recipe **`1`–`4`** inside modals |
| **`I`** | Toggle **Inventory** (`10×4` grid + equipment; opens side-by-side with Stats) |
| **`Tab`** | Toggle **Character Stats** (opens side-by-side with Inventory) |
| **`C`** | Open **Horadric Cube** (`--endgame`) · Toggle Stats outside endgame |
| **`V`** | Toggle **32-Slot Shared Clan Vault** |
| **`X`** | Toggle **24-Item Holy Grail Codex** |
| **`M`** | Toggle top-left **`Map.map`** full-color automap |
| **`Shift+M`** | Cycle minimap opacity |
| **`Q`** | Toggle **Quest Log** (opens Codex in `--endgame`) |
| **`K`** | Open Spellbook |
| **`E` / Right Click** | Cast active spell; hold right click to cast with smart aim assist |
| **`J`** | Use Ki potion |
| **`5` / `6`** | Use Antidote / Restorative potion in gameplay |
| **Hold `Alt`** | Show ground item labels |
| **Inventory: Right Click / Shift+Click** | Quick-equip / quick-stash or sell; hover to compare stat deltas |
| **Mouse wheel** | Scroll modal panels |
| **`B`** | Open Blacksmith |
| **`N`** | Open Priest |
| **`Y`** | Open Daimyo / Reserves |
| **`T`** | Open Tactics |
| **`F`** | Cycle formation |
| **`F2` / `F3` / `F4`** | Set Aggressive / Defensive / Hold tactical stance |
| **`P`** | Toggle **Waystone / Gate Portals** modal |
| **`F5` / `F9`** | Quick Save (`F5`) · Vault checkpoint commit (`F9`) |
| **`F1` / `O` / `Esc`** | Toggle Help (`F1`) · Open Options (`O` / `Esc`); `Esc` also closes open modals |
| **`F8`** | Toggle Enhanced ↔ Classic 2001 visuals live |
| **`Ctrl+F11`** | Toggle GPU bloom live |

## CLI Launch Options (`todport`)

| Flag | Description |
| :--- | :--- |
| `--gamedir PATH` | Path to unmodified retail or GOG *Throne of Darkness* archives (default from `settings.ini` `game.dir`) |
| `--settings PATH` | Alternative `settings.ini` path |
| `--skip-title` | Bypass the title screen and enter gameplay directly |
| `--import-orig-save PATH` | Read-only import of an original `.sav` into native `.todsav`, then exit |
| `--mute` | Mute audio |
| `--no-audio` | Disable audio output |
| `--classic` | Start in authentic 2001 Classic visuals; set `video.enhanced=1` in `settings.ini` for Enhanced visuals |
| `--no-bloom` | Disable GPU bloom |
| `--bench-fps N` | Benchmark N uncapped rendered frames |
| `--fps-cap N` | Cap playable frame rate at `0..360` (`0` selects automatic pacing) |
| `--width N`, `--height N` | Window size (`320..4096`, default **`800×600`**) |
| `--coop N` | Local shared-screen player count (`1..4`, default `1`) |
| `--difficulty D` | `base`, `easy`, `medium`, or `hard` (default `base`) |
| `--mod-dir PATH` | Extracted Aklimovich `v1.8` overlay directory (hash-verified before mounting) |
| `--patch3 PATH` | Mount an optional `Patch3.lot` overlay last |
| `--endgame` | Enable procedural Endgame (Horadric Cube, Shared Vault, Holy Grail Codex, Rifts) |
| `--endgame-seed N`, `--depth N` | Procedural world seed (`--endgame-seed`) and starting depth (`--depth`, default `1`) |
| `--hardcore` | Enable Endgame permadeath (requires `--profile-dir PATH` for the Fallen Ledger) |
| `--profile-dir PATH` | Persistent profile directory for Shared Vault, Codex, and Fallen Ledger |
| `--level NAME` | Override starting level |
| `--save PATH`, `--load PATH` | Specify quick-save file target or load save at startup |
| `--seed S`, `--ticks N`, `--replay N`, `--smoke-play N` | Deterministic headless simulation, FNV-1a/64 replay verification, and smoke gates |

## Screenshots Gallery (`800×600` & Feature Views)

| Screenshot | Screenshot |
| :--- | :--- |
| ![Simultaneous Character Stats and 10x4 Inventory at 800x600](docs/screenshots/tod-v02-stats-inv-800.jpg) | ![Native 800x600 shrine and Quest UI](docs/screenshots/tod-v02-shrine-800.jpg) |
| ![Horadric Cube transmutation altar at 800x600](docs/screenshots/tod-v02-horadric-cube.jpg) | ![Citadel HUD](docs/screenshots/tod-v01-01-citadel-hud.jpg) |
| ![Character Stats](docs/screenshots/tod-v01-02-character-stats.jpg) | ![Four-player co-op](docs/screenshots/tod-v01-03-coop-4p.jpg) |
| ![Dungeon boss](docs/screenshots/tod-v01-04-dungeon-boss.jpg) | ![Inventory](docs/screenshots/tod-v01-05-inventory.jpg) |
| ![Shared Clan Vault](docs/screenshots/tod-v01-06-shared-vault.jpg) | ![Four-slot Horadric Cube panel](docs/screenshots/tod-v01-07-horadric-cube.jpg) |
| ![Aklimovich v1.8 shrine](docs/screenshots/tod-v01-08-v18-shrine.jpg) | ![Holy Grail Codex](docs/screenshots/tod-v01-09-holy-grail-codex.jpg) |

## Quality Gates

- `31/31` Release CTest passing (`-Wall -Wextra -Werror`, 0 warnings).
- `31/31` ASan / UBSan / LSan CTest passing (0 memory leaks).
- Release `-O3` x86_64 measurements: Classic `148.6 -> 273.8 FPS`, Enhanced `157.8-164.8 -> 175.7-178.5 FPS`, and startup `201 -> 66 ms`.
- Khadas VIM1S live benchmark (Cortex-A35 × 4, Mali-G31 MP2 Panfrost, Wayland `1024×768`): CPU `world_view_render` `6.54 ms` (`152.9 FPS`); live GLES2 `68.7 FPS` (`sharp`/`linear`), `63.7 FPS` (`sharp2x`), and `59.3–59.6 FPS` (`sharp2x`/`crt` with GPU bloom).
- `./tools/check-clean.sh` clean repository check passing.
- Deterministic replay (`--replay 2000 --seed 1`: `0x370001a4599f5b06`), smoke-play (`--smoke-play 120`: `0x4df85a375254f728`, Aklimovich Easy `--smoke-play 600`: `0xaa4965e729834150`), Linux x86_64 `.run` install + smoke-play, Windows 64-bit NSIS + Wine smoke-play, and macOS Apple Silicon (`22/22` ctest + 1 skipped `check_clean`, staged replay `0x370001a4599f5b06`); Linux aarch64 cross-built and structurally verified.
- Limits: co-op is local-only, shared-screen, and limited to 1–4 players, with camera-owner handoff/succession and a screen-boundary guard. Online/LAN networking, more than four players, and original competitive multi-clan / Dark Warlord succession remain out of scope under D-004 / OPEN-013. Unparsed sections in legacy unframed binary saves (clan, gold, quests, world) and absent optional sections remain reported as unmapped. Throne Patch 1.3.2 beta is archived under `mods/extras/` and unused by the engine.

## Legal Notice

`todport` is an independent, clean-room C11 & SDL2 engine reimplementation containing zero original Click Entertainment / Sierra game code or copyrighted game assets. You must supply your own lawful GOG or retail copy of *Throne of Darkness* (2001). Not affiliated with or endorsed by the original rights holders.

## settings.ini keys

Use INI sections such as `[video]` with `width=800`. Relative `game.*`
paths resolve against the settings file's directory.

| Key | Default | Description |
|---|---|---|
| `video.width` | `800` | Canvas width (320–4096) |
| `video.height` | `600` | Canvas height (240–4096) |
| `video.fullscreen` | `0` | Fullscreen when nonzero |
| `video.fullscreen_mode` | `desktop` | Fullscreen mode: `desktop` or `exclusive` |
| `video.display` | `sharp2x` | `sharp`, `linear`, `sharp2x`, or `crt` |
| `video.scale` | `1` | Window scale (1–8) |
| `video.vsync` | `1` | Vsync when nonzero |
| `video.bloom` | `1` | GPU selective bloom when nonzero |
| `audio.master` | `80` | Master volume (0–100) |
| `audio.music` | `70` | Music volume (0–100) |
| `audio.sfx` | `90` | Sound effects volume (0–100) |
| `audio.reverb` | `auto` | Environmental reverb: `auto`, `hall`, `cavern`, `outdoor`, `sanctum`, or `off` |
| `audio.mute` | `0` | Mute audio when nonzero |
| `ui.prompts` | `auto` | On-screen control prompts: `auto`, `on`, or `off` |
| `window.pause_unfocused` | `1` | Pause and mute on focus loss when nonzero |
| `tick.hz` | `30` | Simulation tick rate (1–1000; provisional) |
| `game.dir` | unset | Game installation directory |
| `game.mod_dir` | unset | Extracted Aklimovich tier directory root |
| `game.patch3` | unset | Patch3.lot overlay path |
| `game.difficulty` | `base` | `base`, `easy`, `medium`, or `hard` |
| `game.coop` | `1` | Local player count (1–4) |
| `game.auto_loot` | `1` | Automatically collect consumables when nonzero; also configurable in Options |
| `game.endgame` | `0` | Set to `1` to enable procedural endgame |
| `game.hardcore` | `0` | Set to `1` to enable endgame permadeath |
| `game.profile_dir` | unset | Endgame profile directory; required for hardcore |
| `game.start_level` | `Citadel1_Shrine` | Starting level name |

F8 toggles visuals, F11 toggles fullscreen, Shift+F11 cycles display modes, Ctrl+F11 toggles GPU bloom, and F12 saves a
screenshot. Use `--continue` to resume the autosave when present; `--load`
takes precedence.

## Building from source

Install a C11 compiler, CMake, Ninja, and SDL2 development files, then run:

```sh
cmake -S . -B build -G Ninja
cmake --build build
ctest --test-dir build --output-on-failure
```

For AddressSanitizer and UndefinedBehaviorSanitizer, configure a separate build with `cmake -S . -B build-asan -G Ninja -DTOD_SANITIZE=ON` and build and test it in the same way. For aarch64 release builds, set `TOD_AARCH64_SYSROOT` to a Debian/Ubuntu sysroot containing `libSDL2-dev`; for example, create one with `debootstrap --arch=arm64` and install `libsdl2-dev` with apt.

## Project layout

| Path | Contents |
|---|---|
| `src/` | Engine source |
| `tests/` | Tests |
| `installer/` | Installer source |
| `tools/` | Format and platform tools |
| `docs/` | Architecture, plans, and format research |
| `manifests/` | Game and mod file manifests |

See [ARCHITECTURE.md](ARCHITECTURE.md), [ROADMAP.md](ROADMAP.md), [DECISIONS.md](DECISIONS.md), and [CREDITS.md](CREDITS.md) for more detail.

## Contributing

Follow the clean-room rules in [CONTRIBUTING.md](CONTRIBUTING.md) and [LEGAL.md](LEGAL.md). Do not contribute original game code or assets, or decompiled material.

## License

Todport's own code is [GPL-3.0-or-later](LICENSE); project documentation is [CC BY 4.0](LICENSE-docs). Mods remain under their authors' own terms; see [CREDITS.md](CREDITS.md).

## Trademark note

This is an unofficial project. Throne of Darkness is a trademark of its owners. It requires your own GOG copy, version 1.2.18.
