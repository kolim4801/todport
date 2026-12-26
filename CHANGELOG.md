# Changelog

## 1.0.1

- Fixed original binary and text save import in `src/sim/orig_save.c`, which could lose gold, quest, campaign, and world/door state. Adds checksummed `TODB0001` TLV binary framing alongside legacy heuristic fallback, validates `World.ini` levels, and reports structured validation status, line/byte offsets, and unmapped sections.
- Fixed campaign completion quest-area matching in `src/sim/quests.c` for actual `World.ini` level names, including `DrkCitadel_05Lair` / Tenkai for SQ11 and `DrkCitadel_06Shrine` / Dark Warlord for SQ12 victory and NG+ unlock. Hardened atomic level-reload staging in native save decoding (`src/sim/game_save.c`).
- Fixed camera handoff in local four-player co-op in `src/sim/game.c`, `src/sim/game_save.c`, and `src/main.c`. When Seat 0 is down, spells, potions, targeting, and auto-loot route to living heroes. Native save v15 preserves clan names and camera ownership.
- Includes post-1.0.0 fixes for local co-op controller interaction binding, solo controller secondary cast and 60 FPS software pacing, window-focus audio/cinematic clock handling, quest-modal hit-test alignment, and RMB targeting.

## 0.3.0

- Added a clean-room native audio engine with original MP3 level music from `Stream.lot` via CC0 `minimp3`, and PCM 8/16-bit, IMA ADPCM, and MP3-in-WAV sound effects from `Base.lot`, `Samurai.lot`, `Characters.lot`, and `Quests.lot`. It includes a deterministic 16-voice stereo mixer, 16 MiB LRU cache, SDL2 output, `--mute` and `--no-audio`, and `[audio]` master, music, sfx, and mute settings.
- Added an in-game Options & Save Slots menu (`O`, `Esc`, or gamepad Start), with live display mode, fullscreen, VSync, audio volume and mute, prompt mode, and five numbered save slots (`todport_slot1..5.todsav`) preserving Hardcore, Profile, and Vault invariants.
- Added gamepad and four-player co-op on-screen control prompts (`ui.prompts=auto|on|off`) and updated `F1` help.
- Hardened IMA ADPCM `fact` trimming, mixer voice-busy handling, small-canvas Options layout, numbered slot quicksave isolation, dotted INI key persistence, macOS extended ACL inspection, and Windows UTF-8 `settings.ini` handling.

## 0.2.1

- Added Windows NSIS installers and portable ZIPs, and macOS DMG packages.
- Added macOS and Windows platform support and improved test portability.

## 0.2.0

- Added sharp, linear, sharp2x, and CRT display modes, F11 fullscreen controls, and F12 screenshots.
- Added autosave, a one-click Linux installer, and offline mod packages.
- Published the public source repository.
