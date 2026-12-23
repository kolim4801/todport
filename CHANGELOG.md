# Changelog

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
