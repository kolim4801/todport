# Decision log

Baseline date: **2026-11-17**. This log distinguishes binding owner/repository
policy from proposed engineering details and unresolved evidence. It does not
claim fresh owner approval of assumptions. Sources for game facts are in the
[research survey](docs/formats/research-notes.md).

## D-001 — Independent clean-room implementation

**Accepted, binding AGENTS/LEGAL.** Write a fresh engine from facts-only format
and behavior notes. No original code, decompiler output, pseudocode, binary
snippets, game assets or copied community implementation enters the repository.
Black-box probes first; private RE only for unanswered questions. Use synthetic
fixtures; necessary derived owner-copy dumps remain private and outside releases.
Record evidence exposure honestly; one agent is not a claimed independent pair
of clean-room teams.

## D-002 — C11 and small dependency surface

**Accepted, binding owner/repository policy.** C11 only, SDL2, CMake + Ninja,
clang/gcc, no Python, no C++ core. Tools/helpers also use C11. Additional
dependencies need a written measured size/licence justification before adoption.
Other codec and installer libraries remain undecided. No static LGPL library
linkage in releases. Build in `build/`; set `TMPDIR` to a directory with enough space.

Phase 3 Slice 3a approves the existing `lieff/minimp3` CC0 1.0 Public
Domain header from the sibling revenant-port project. The unchanged header is
76,831 bytes and provides MP3 decoding through one C11 translation unit with
no transitive library dependencies. MP3 is required for raw music and
MPEG Layer-3 WAV playback.

## D-003 — Additions freeze and input/reference requirements

**Accepted, owner requirements dated 2026-11-17 (AGENTS rule 2).** Preserve the
original feature set. The complete additions allowlist is: controller support on
all screens; **touch for menus only**; local couch coop for **up to four humans on
one shared screen**, continuously controlling their own heroes, with a mandatory
invisible screen-boundary guard; **NG+ with three difficulties built on official
mods**, integrated as first-class runtime content. Mouse/keyboard remains the
reference. No split screen or touch gameplay. Everything else needs explicit
owner approval recorded before work. Controller support does not authorise aim
assist or combat rebalancing.

## D-004 — Local-only multiplayer override

**Accepted, binding AGENTS rule 3 and owner request.** No online play or networking
stack. The source game's LAN/online entry routes, server storage and human counts
above four are outside this implementation. Preserve their inventory evidence
and mark the scope override honestly. Shared-castle hero allocation informs the
couch model (survey §3). Treatment of competitive clans/Dark Warlord succession
is **unresolved OPEN-013**; this decision does not silently delete their gameplay
or authorise new local adversarial modes. Do not claim literal complete original
multiplayer parity while that conflict remains unresolved.

## D-005 — Deterministic sim and persistence

**Accepted direction, binding determinism requirement.** Fixed ticks, seeded RNG,
stable ordering, replay-friendly state from L0. Proposed integer/fixed-point
sim and explicit RNG streams support cross-architecture reproduction. The 30 Hz
bootstrap rate is provisional pending P-01, not a discovered original constant.
Canonical versioned saves include pending events/RNG/coop/content identities.
Original-save import/export claims require OPEN-010 evidence; never overwrite
owner saves or silently discard unrepresentable state.

## D-006 — VIM1S budgets are gates

**Accepted policy; initial numeric engineering targets.** Linux x86_64 and ARM64,
minimum Khadas VIM1S, GLES2 plus software fallback. Adopt MASTER-PLAN §7 as the
initial acceptance contract: 192 MiB steady / 384 MiB peak RSS, 512 MiB total
cgroup ceiling, 30 fps targets for both specified render paths, and explicit
load/tick/media limits. These are unmeasured targets, not promised results.
Perf-relevant work needs ARM64 proxy measurement before merge; real VIM1S
confirms gates. Any budget relaxation requires a new owner-approved entry.

## D-007 — Project licences

**Accepted, binding LEGAL §6.** Newly written code is GPL-3.0-or-later;
new documentation is CC BY 4.0. Existing [LICENSE](LICENSE) and
[LICENSE-docs](LICENSE-docs) are the licence texts. These licences do not cover
original game/mod content or cited third-party material. No original content is
redistributed, regardless of whether a download is free of charge.

## D-008 — Owner content and official-mod provenance

D-012 resolved OWN-2/OPEN-003 content provenance and kept D-008's handling rules in force.

**Accepted handling policy (content identity resolved in D-012; runtime mount remains gated on hash verification).** Import separately
supplied lawful data read-only, validate hashes/provenance and use immutable
runtime overlays. Distribute integration code/metadata, never mod files. Missing D-012 mod
content (Aklimovich v1.8 / Patch 1.3.2) leaves parity-only mode usable; dependent saves fail clearly.
D-012 resolved the OWN-2/OPEN-003 provenance blockers by approving Aklimovich v1.8 and Patch 1.3.2 as owner-supplied content.
D-012 established Aklimovich v1.8 as the source for the three difficulty tiers and NG+ behavior.

## D-009 — Single writer and bounded delivery

**Accepted, binding AGENTS.** One agent/writer; no concurrent delegation. Future
watchdog work follows CHECKLIST.md and ≤35-call slices in ROADMAP, including
validation and handover. This bootstrap task writes only the requested seven
Markdown documents and performs no staging/commits. Future commits follow the
codex-oauth + gpt-6.1-sol hook review; only a confirmed `VERDICT: FAIL` blocks,
outages warn. Bypass is a conscious separate action, never routine policy.

## D-010 — Evidence corrections and unresolved claims

**Recorded finding, not a change to authorised gameplay scope.** Current GOG
attribution is CLICK / Activision Publishing; historical sources identify Sierra.
The Zono/Asmik/Titus premise is unsupported (OPEN-001). No authenticated official
NG+ mod set or tactical order-while-paused feature was established. Keep unknowns
as OPEN/OWN blockers and distinguish proposals from original behavior. Correcting
the binding attribution files is outside this docs-only file allowlist.

## D-011 — Shared-screen coordination design

**Proposed implementation within D-003; validate during L0/L5.** Separate camera
ownership from hero/party leadership. Collision-aware projected safe bounds
constrain non-owners and camera movement; all active humans stay visible. Hand-off
changes camera guidance only. Group transitions handle separate areas atomically;
no off-screen players, forced teleport rescue or split-screen fallback. Coop
modal/disconnect pause is a proposed coordination policy, distinct from original
solo pause behavior. Canonical equations and acceptance cases are MASTER-PLAN §5.

## D-012 — NG+/difficulty content resolved: Aklimovich v1.8, overlay-only (owner 2026-11-17)

**Owner decision (2026-11-17).** The **Aklimovich Overhaul & Balance Patch
v1.8** (community release, prerequisite Patch 1.3.2; survey S12) IS the difficulty
content of this port: its three map/tier sets are the three difficulty tiers and
carry the New Game Plus flow. This resolves OWN-2/OPEN-003 provenance hunting —
no "official mods" are required and none will be substituted.

Integration requirements (binding):
1. **Seamless, first-class**: tiers/NG+ are presented as native difficulty/NG+
   flow in menus, sessions and saves — not as a bolted-on mod loader UI.
2. **Zero game-file modification**: "kein game files ändern" — base install stays
   byte-identical; the mod's replaced data (e.g. `Patch3.lot`) resolves at load
   time via the VFS overlay (MASTER-PLAN §6). No patch installers executed.
3. **Hash-verified**: package + unpacked tree hashed against manifests/ before the
   layer mounts; corrupted/mismatched content is rejected with base parity intact.
4. Mod files are never committed or redistributed by this repository.

## D-013 — Procedural Endgame Dungeons & D2-Style Replayability Systems (owner approved 2026-11-27)

**Scope.** The opt-in **Endgame / D2-Enhanced Mode** layers strictly on top of
verified owner content and the D-012 Aklimovich v1.8 overlay. **Base Parity Mode**
remains fully faithful and untouched. Each mode uses separate ruleset and save
fingerprints to prevent silent mixing of saves. Original game files remain
byte-identical, and no assets are committed.

**Entrances and generator.** Non-destructive runtime hooks at caves, portals,
houses, and shrines teleport the party into seeded, procedurally generated
multi-floor dungeons. Four-player couch co-op uses the atomic group-transition
protocol in MASTER-PLAN §5.3. L1-08 (`OPEN-019`, `World.lot` format decode) gates
the choice of generator backend.

- Tile/block-based maps synthesize true D2-style isometric floor layouts from
  verified owner biome tilesets, with rooms, corridors, caverns, shrines, and bosses.
- Monolithic pre-rendered quads form a procedural Endless Realm / Rift chain by
  stitching randomized biome quad sequences with procedural `.rex`/`.lex` props,
  traps, chests, and shrines, plus lighting variations, portal graphs, and encounter
  and boss waves.

**Eight D2-style endgame systems.** All use dedicated `tod_rng` streams for
determinism and must meet the VIM1S budgets in MASTER-PLAN §7.

1. **Repeatable World/Instance Reset.** Carry clans and samurai into fresh solo
   or four-player co-op instances on Easy, Medium, or Hard, with toggleable quests.
   Resets are Endgame-ruleset-scoped and driven by a persisted 64-bit world seed.
   Resets preserve each clan's immutable `clan_id` and the partition's
   `next_clan_id` unchanged. Base Parity save continuity stays untouched.
2. **Endless Scaling Depth and Rotating Corrupted/Terrorized Regions.** Depth is
   a saturating unsigned integer (`uint32_t`, starting at `1`, saturating at
   `UINT32_MAX`), and scaled enemy stats, resistances, and drop curves use
   saturating fixed-point arithmetic clamped to documented safe ceilings (zero
   wraparound). Terrorized regions scale to party level, boost unique and Tier-3
   drops, and rotate on a deterministic simulation schedule (fixed simulation-tick
   intervals or instance resets via a dedicated `tod_rng` stream, zero wall-clock
   dependence). Endgame saves and replay checkpoints persist the complete
   canonical simulation state per `ARCHITECTURE.md` Save strategy (active
   dungeon/floor/layout, world/quest state, entities/affixes/items, pending
   combat/AI/status events, hero/session/camera state, rotation index/epoch, and
   full `tod_rng_save` `4 × uint64_t` stream states) for bit-identical save/reload
   and mid-run resume.
3. **Elite and Champion Monster Packs.** Roll Extra Fast, Extra Strong, Cursed,
   Elemental Enchanted, Teleporting, and Aura-bearing affixes using existing
   spells and statuses.
4. **Boss Portal Keys, Waystones, and Rolled Dungeon Modifiers.** Roll modifiers
   for density, curses, twin bosses, and magic-find or Tier-3 bonuses.
5. **Native Shared Clan Stash / Vault & Partitioned Atomic Profile Container.**
   Use one checksummed, versioned, atomic Endgame profile container per ruleset
   partition (separate Softcore Endgame and Hardcore Endgame containers; Base
   Parity Mode never opens, reads, or writes either container; original game
   saves stay untouched). Each container stores all partition-scoped mutable
   state together: Endgame clans, partitioned Shared Clan Stash, partitioned
   Collection Codex, and (in Hardcore) the Hardcore Fallen Ledger, stamped with
   ruleset and content fingerprint, along with the partition's persisted
   `next_clan_id` counter. Every Endgame clan receives an immutable
   `uint64_t clan_id` allocated monotonically from that counter. Allocation
   checks against `UINT64_MAX` before advancing the counter and rejects
   exhaustion without wrapping to zero. IDs are never reused after deletion
   or death. Live writable sessions serialize access
   with an exclusive per-partition OS lock (`flock`) on a dedicated, never-replaced per-partition sidecar lockfile (never the renamed container inode), validate the strictly
   monotonic `(uint64_t generation, uint64_t revision)` pair, replace containers atomically per
   `ARCHITECTURE.md` Save strategy, and fail closed on corrupt primary
   containers. The concrete container layout, locked per-partition temp cleanup,
   durable sync/retry/I/O-fault recovery state machine, and atomic container
   rollover are specified and fault-injection tested in `L6-01b`.
   `L6-01b` recovery retains the full pending save/death payload in memory
   across retries. A pre-rename failure leaves on-disk `(g, r)` unchanged,
   so the retry writes from `(g, r)` to the next step. Once `rename` commits
   `(g', r')`, immediately advance the session's expected pair to `(g', r')`
   so a retry after a directory-sync failure writes a fresh atomic container
   from `(g', r')` to the next step. If a terminal retry at
   `(UINT64_MAX, UINT64_MAX)` still fails sync, fail closed as an unrecoverable
   offline storage fault under D-004 without wrapping or reviving the dead clan.
   Normal
   commits increment `revision`. Rollover increments `generation` and resets
   `revision = 1` while atomically carrying over all clans, stash, Codex, and
   Fallen Ledger intact, plus the unchanged `next_clan_id`. The Hardcore Fallen
   Ledger has a fixed maximum entry capacity specified in `L6-01b` within
   the VIM1S §7 memory budgets. Both version counters
   are checked against `UINT64_MAX` and never
   wrap. Revision checks compare the full pair, so reused revision numbers
   from an older generation can never pass.
   **`L6-01b` step budgets.** Let `R = remaining_steps` before
   `(UINT64_MAX, UINT64_MAX)` and `L = living_hardcore_clans`.

   **Softcore.** Writable session admission and ordinary saves require
   `R >= 2` before writing, leaving `R >= 1` after the initial rename.
   Only the single post-rename retry may reach `(UINT64_MAX, UINT64_MAX)`.
   Any rename leaving `R < 2` immediately makes the partition read-only,
   even with directory sync pending. Only the in-flight commit may finish
   using its single retry. Refuse further ordinary saves and writable
   admissions in-session and across restarts.

   **Hardcore.** Each living clan reserves one Fallen Ledger slot and two
   steps for its live death commit and single post-rename retry. Maintain both
   `R >= 2 * L` and `L + fallen_ledger_entries <= max_capacity`. Fail closed
   as corrupt on load if `(L > 0 && R < 2 * L)` or
   `L + fallen_ledger_entries > max_capacity`. Derive the partition mode from
   the current counters.

   - **Normal writable (`R >= 2 + 2 * L`).** Admit writable sessions.
     Every ordinary save, including clan deletion, requires
     `R >= 2 + 2 * L` before writing and leaves `R >= 2 * L` after any retry.
     Clan creation also requires `L + fallen_ledger_entries < max_capacity`,
     `next_clan_id < UINT64_MAX`, and `R >= 2 + 2 * (L + 1)` before writing,
     leaving `R >= 2 * (L + 1)` after any retry. Any rename leaving
     `R < 2 + 2 * L′`, where `L′` is the resulting living count, immediately
     transitions to death-only if `L′ > 0` or read-only if `L′ == 0`, even
     with directory sync pending. While the commit is in flight, only its
     single retry may proceed.
   - **Closing / death-only (`L > 0` and `2 * L <= R < 2 + 2 * L`).** Refuse
     ordinary writable admission, ordinary saves, and new clans in-session
     and across restarts. Continue to admit locked death-only play sessions
     for surviving living Hardcore clans across restarts. A live death commit
     may use the dying clan’s reserved ledger slot and two steps, reducing
     the living count from `L` to `L - 1` and preserving `R′ >= 2 * (L - 1)`.
   - **Read-only (`L == 0` and `R < 2`).** Refuse all writable and death-only
     sessions.

   Hardcore may reach `(UINT64_MAX, UINT64_MAX)` only on the last living
   clan’s post-rename death retry (`L == 1` to `L′ == 0`) or on an ordinary
   save’s post-rename terminal durability retry when `L == 0` before the save
   and after it.

   **Post-rename retry failure (both modes).** After a directory-sync
   failure, `L6-01b` permits at most one full-rewrite post-rename retry
   per commit. The initial rename and retry consume at most two steps total.
   Any failure during the retry immediately fails closed under D-004 as an
   unrecoverable offline storage fault. Forbid counter wrap, UI deadlock,
   returning to menus or gameplay alive, and any further commits or writable
   admissions in the current process until Quit Application. After restart,
   admission is derived solely from the valid persisted on-disk container
   under the D-004 trust boundary (with no hidden secondary state file; for
   a post-rename Hardcore death retry failure, the renamed container already
   records the dead clan in the Fallen Ledger). For a live Hardcore death,
   enter the terminal **Unrecoverable Storage Fault**
   dialog offering ONLY **Quit Application** (no **Retry Commit**).
6. **Blacksmith / Shrine Transmutation and Cube Recipes.** Upgrade component
   tiers (including to Tier-3), reroll affixes, and reforge sockets atop
   Aklimovich v1.8.
7. **Optional Loot Filter / Highlight and Collection Codex.** Highlight loot
   with Alt or a pad button. Store the Collection Codex inside the partitioned
   atomic Endgame profile container (separate Softcore vs. Hardcore Codex,
   persisted atomically with the container; discovery metadata only, never
   feeding into RNG or drop rolls).
8. **Pinnacle Uber Bosses, Mastery, and Hardcore.** Open Pinnacle Uber Boss
   portals with key fragments, with optional saturating `uint32_t` Mastery
   progression and opt-in Hardcore/Ironman clan mode.
   Item 5 (`L6-01b`) governs step budgets and admission, including locked
   death-only admission for surviving living Hardcore clans across restarts
   when `L > 0` and `2 * L <= R < 2 + 2 * L`.
   For a live Hardcore death commit, `L6-01b` allows at most `3` automatic
   pre-rename write attempts.
   Pre-rename failures leave the on-disk `(generation, revision)` unchanged.
   If all attempts fail, retain the pending death in memory and enter a
   blocking **Storage Write Fault** dialog offering ONLY user-triggered
   **Retry Commit** (to retry the pre-rename write if storage recovers)
   or **Quit Application**, with no return to menus or gameplay alive under
   D-004. A failed post-rename retry during a live death commit enters the
   terminal **Unrecoverable Storage Fault** dialog offering ONLY
   **Quit Application**. During live play, Hardcore
   death uses its pre-reserved slot to record the clan's immutable `clan_id` in the Hardcore Fallen Ledger inside the Hardcore
   container and immediately invokes the synchronous `L6-01b` atomic container
   commit before returning to menus (failing closed on unrecoverable I/O errors without deadlocking the
   UI or silently resuming a dead clan alive). Reject loading any Hardcore clan
   whose ID is in the Fallen Ledger. Resets preserve IDs and deleted slots
   never recycle them, so neither can bypass or collide with the ledger.
   Before playback (`L6-01c`), verify that the replay header's recorded ruleset
   ID and VFS content fingerprint match the currently mounted immutable base
   and D-012/D-013 content layers. Fail closed on mismatch per the
   `ARCHITECTURE.md` Replay header contract.
   `L6-01c` enforces bounded header and section lengths, supported versions,
   matching ruleset and content fingerprints, embedded snapshot checksums
   (clan, Shared Stash, Codex, and checkpoint when present), checked size
   arithmetic rejecting multiplication/addition overflow, and explicit
   decoded-state quotas on all decoded counts and dimensions (map
   width/height/tiles, floor/room counts, entities, affixes, items, stash/Codex
   entries, and pending events) within VIM1S §7 memory budgets before allocating
   buffers or entering simulation. Before allocating buffers or entering
   simulation, use overflow-checked summation to enforce an aggregate replay
   memory ceiling within VIM1S §7 memory budgets across all replay
   allocations combined, including decoded initial snapshots, the mid-run
   checkpoint when present, the decoded command stream, and playback
   buffers. Reject replays whose individually valid sections together exceed
   the aggregate ceiling.
   Before entering simulation, require semantic
   validation of decoded snapshots and checkpoints, including in-bounds
   coordinates against decoded map/floor geometry, valid walkable/room/floor
   indices, valid non-dangling entity/item/affix/stash/Codex/event
   cross-references, no duplicate active IDs, and valid RNG stream state.
   Validate the recorded command stream structurally and semantically before
   entering simulation, or validate each streamed chunk before dispatch
   while enforcing stream-wide limits and ordering across chunks. Require
   bounded total and per-tick command counts, monotonically non-decreasing
   tick order across commands and chunks anchored at the header/checkpoint
   start tick, valid player/seat indices matching the embedded coop session
   setup and active roster, and valid command opcodes and payload bounds.
   Enforce an explicit maximum replay tick span (`final_tick - start_tick`)
   and a total simulated tick budget. Use overflow-checked integer
   arithmetic to validate the declared header/end tick and every command
   tick delta relative to `start_tick`. Require `start_tick <= command_tick
   <= final_tick` for every recorded command. Fail closed on any command
   with `command_tick < start_tick` or `command_tick > final_tick`, or any
   overflowing command tick, before simulation or before dispatch for
   streamed chunks.
   Verify these checks, including overflowed counts, out-of-quota
   dimensions, dangling references, out-of-bounds coordinates,
   aggregate-budget exhaustion, excessive or overflowing replay tick spans,
   commands after `final_tick`, and malformed, out-of-order, or
   invalid-player command streams, with synthetic malformed and oversized
   replay tests (OPEN-017 / B-014).
   Every Endgame replay header, for both fresh runs starting with existing
   clan gear and stash and mid-run resumed runs, embeds the ruleset ID and VFS
   content fingerprint, the initial run/world configuration (`64-bit world seed`,
   difficulty tier, quest toggle, NG+ cycle, Depth/Waystone parameters, logical
   viewport, and coop session setup), the complete initial active clan, hero,
   gear, and Mastery snapshot, the partitioned Shared Clan Stash with
   checksum, the Codex, and initial `tod_rng_save` stream states and
   Terrorized rotation state. Hardcore headers embed only the active replay
   clan's initial alive/fallen status (O(1) memory), with no multi-clan
   Fallen Ledger loaded into replay memory. Mid-run resumed recordings
   additionally embed the full canonical mid-run simulation checkpoint
   (dungeon seed/floor/layout, world/quest state, entities/affixes/items,
   and pending events).
   Playback uses embedded
   replay-header snapshots and immutable hash-verified VFS content without
   reading or mutating any live mutable profile containers,
   locks, Shared Stash, Codex, Fallen Ledger, or clan saves (replay Hardcore
   death updates in-memory state only). An abrupt process crash
   (`SIGKILL`/fatal crash), power loss, permanent hardware/read-only filesystem
   failure prior to durable death commit, choosing Quit Application in the
   pre-rename Storage Write Fault dialog without a successful Retry Commit
   (exiting without modifying disk, with no hidden secondary shadow file), or
   manual external local file replacement can allow the last durable pre-death profile to be
   reloaded. This is an accepted offline single-player storage trust boundary
   under D-004 (no remote server or DRM).
