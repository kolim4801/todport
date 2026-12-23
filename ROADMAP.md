# Roadmap — watchdog-sized work

As of 2026-11-27, **L0-01..L0-09 are complete**. The live VIM1S §7.1 baseline was
measured on 2026-11-17. L1-01 and L1-15 are staged. L1-03..L1-05 (LOT and XML.BIN
specs/readers) are complete. L6 (D-013) adds opt-in procedural endgame dungeons and D2
replayability. [MASTER-PLAN.md](docs/plan/MASTER-PLAN.md) defines the gates (§8),
parity scope (§1), and OPEN/OWN identifiers (§9).

## Dispatch contract

One repo, one agent, one writer. CHECKLIST.md is the external organiser's live
symlink; this pass does not edit it. Every slice below has an estimated ceiling
of **35 tool calls**, including inspection, implementation, relevant verification
and handover. Target ≤25 working calls and reserve ≥10 for validation/closure.
If the configured time cap or this call cap approaches, stop at a reviewable
boundary and record remaining work; do not start another subsystem. Split large
data families into numbered sub-slices with the same cap.

Each dispatch carries prerequisites, exact inventory/OPEN IDs, allowed files,
output and verification. Future slice notes must state changed files, checks,
remaining blockers and next action. Do not mark a blocked gate complete because
its synthetic tests pass. Keep future `check-clean` green; until L0 creates it,
use scope/whitespace checks and report its absence. This pass performs no git
writes. Future commits must follow AGENTS' hook gate; no bypass is pre-authorised.

Build in `build/`; set `TMPDIR` to a directory with enough space. All
engine/tools/helpers are C11, no Python.

## L0 — asset-free foundations

**L0-01..L0-09 are complete.** On 2026-11-17, host ctest passed 12/12, ARM64 QEMU
verification passed, and live VIM1S kmsdrm/wayland runs established the §7.1
baseline in [MASTER-PLAN.md](docs/plan/MASTER-PLAN.md).

| Slice | Prerequisites | Single deliverable | Acceptance |
|---|---|---|---|
| L0-01 | Docs baseline | C11 CMake/Ninja skeleton, warning policy, test runner, `check-clean` | gcc/clang build; no assets/prohibited language files in release inputs |
| L0-02 | L0-01 | SDL2 lifecycle, paths/settings/logs and clock adapter | Launch/quit, failure handling and user-path smoke checks |
| L0-03 | L0-02 | Synthetic ordered tile/sprite/UI scene using GLES2 | Explicit driver report; clipping/ordering/readback checks |
| L0-04 | L0-03 | Same scene through software renderer | Same ordering/coordinates, measured blend tolerance |
| L0-05 | L0-01 | Fixed-tick integer state, PRNG test vectors, command log/hash | Same seed/commands match at varied render rates and compiler settings |
| L0-06 | L0-02/05 | Mouse/key/pad command mapping and menu-only touch boundary | Synthetic touch cannot move/attack; device ownership remains distinct |
| L0-07 | L0-03/05/06 | Synthetic four-player ownership, camera and collision-aware leash | Opposite movement, corner, camera hand-off, dead/disconnected owner invariants |
| L0-08 | L0-04/05/07 | Memory/frame/tick/load counters and ARM64 proxy protocol | Cross-architecture hashes; synthetic budget report with environment metadata |
| L0-09 | L0-08, OWN-4 | Minimal VIM1S SDL2/backend/input smoke report | Actual GLES2/software capability and driver/OS recorded; failures remain open |

L0 gate: both render paths work; reproducibility and touch boundaries pass;
ownership/leash prototype works; clean checks and proxy metrics exist. The device
slice may remain separately blocked, but cannot count as on-device evidence.

## L1 — source inventory, formats and reference behavior

`L1-01` (GOG 1.2.18 manifest) and `L1-15` (Aklimovich v1.8 + 1.3.2 staging
manifest) are staged in `manifests/`. `L1-03/04` (.LOT spec, C11 reader/VFS, and
lotx), `L1-05` (XML.BIN spec and typed C11 reader), and `L1-06` (S8 still-image
spec and C11 reader) are complete.

Do not couple all formats to one slice. A reader is not accepted based solely on
one convenient sample; use synthetic malformed cases plus multiple private
owner samples. New format notes are future deliverables, not files from this pass.

| Slice | Prerequisites | Single deliverable | Acceptance |
|---|---|---|---|
| L1-01 | OWN-1 | Edition/language/patch inventory and installer/tree manifests | All files classified; no private data/assets in repository |
| L1-02 | L1-01 | UI/manual feature census and child inventory counts | Every screen/control/content family linked to F-IDs; Q rows retained explicitly |
| L1-03 | L1-01 | LOT facts-only index/compression specification | Bounds/invariants documented, OPEN-006 narrowed; no decomp output |
| L1-04 | L1-03, L0-01 | LOT inspection/reader slice and VFS overlay ordering | Synthetic corrupt/traversal/expansion tests; original tree unchanged |
| L1-05 | L1-04 | XML.BIN specification plus minimal typed reader | Encoding/length/error handling; identify schema families, OPEN-008 |
| L1-06 | L1-04 | S8 still-image specification and reader | Palette/alpha/pivot sample checks; no assumed animation timing |
| L1-07 | L1-06 | Animation/direction/event metadata specification | Compare multiple actor/effect families, OPEN-007 |
| L1-08 | L1-04/05 | First-area map/collision/navigation specification | Geometry versus movement probe agreement, OPEN-009 |
| L1-09 | L1-08 | First-area decoder and bounded data validation | Synthetic broken links/indices; map/trigger references enumerate |
| L1-10 | L1-01/02 | Paired original saves and state-partition notes | Read-only private analysis, version matrix, OPEN-010 |
| L1-11 | L1-04/05 | Media/font/UI/string inventory and signatures | Exact codecs/variants identified or OPEN-011/012 remain blockers |
| L1-12 | L1-02 | P-01 timing/pause/movement baseline | Scenario/repetition/tolerance report; freeze or revise provisional tick |
| L1-13 | L1-02/12 | P-02 party-control observation baseline | Leadership, tactics, override/reserve cases covered |
| L1-14 | OWN-1/3 | P-08 multiplayer mode/allocation matrix | Distinguish retail/beta/advertised behavior, F-33–36 |
| L1-15 | OWN-2, D-012 | Aklimovich v1.8 overlay manifest: hashes, 1.3.2 prerequisite, three-tier mapping, terms | Owner-approved source; runtime-overlay only, zero game-file changes |

L1 gate: all formats needed by the first playable slice have checked specs/readers;
full format/content inventory and reference probes have tracked status. Remaining
media/content families get explicit later slices; “all formats done” is not
inferred from first-area success. OWN-2 (mod package files) can remain open without
halting base RE — D-012 fixed the content identity, only the files are pending.

## L2 — first playable area

| Slice | Prerequisites | Single deliverable | Acceptance |
|---|---|---|---|
| L2-01 | L0 render, L1-06–09 | One original area drawn with actor animation | Layer/pivot/visibility comparison against owner copy |
| L2-02 | L2-01, L1-12 | Reference movement/collision/path following | P-01 held-out routes, no frame-rate effects |
| L2-03 | L2-02, L1-13 | Hero switching and minimal companion command flow | No input loss/duplicate ownership; measured leader rules |
| L2-04 | L2-03 | One melee/ranged encounter with P-03 measurements | Event timing/damage envelope and deterministic replay |
| L2-05 | L2-04 | Minimal HUD, loot/equipment and safe native save slice | No item duplication; save/resume hash continuity |
| L2-06 | L2-05 | ARM64 real-content performance report | §7 proxy gates, peak memory and scene counts recorded |

Gate: a source area is playable with reference mouse/keyboard, actual hero
switching, combat and persistence. Synthetic controller/leash scaffolding is
retained but does not establish complete coop. Performance failures block gate.

## L3 — complete solo simulation and content

The heavy workstream. Each P-family must have a reviewed observation report before
its implementation slice. Split by actor/spell/quest families as necessary;
**each repeated slice remains ≤35 calls**. Avoid a single “finish AI” task.

| Slice | Prerequisites | Single deliverable | Acceptance |
|---|---|---|---|
| L3-01a | L2, OWN-1 | P-03 combat/rule experiment batch | Parameter isolation and held-out case definition |
| L3-01b | L3-01a | Combat/status/death resolution family | P-03 envelopes and ordered simultaneous-event checks |
| L3-02a | L2, OWN-1 | Expanded P-02 role/tactic/formation probes | Role preference, facing, retreat and manual override documented |
| L3-02b | L3-02a | Companion tactics/AI family | Measured behavior across leaders; deterministic navigation budget |
| L3-03a | L2, OWN-1 | Enemy perception/pursuit/group/boss probe family | Acquisition/retarget/flee/return/phase transitions documented |
| L3-03b | L3-03a | Enemy/boss AI family | Held-out cases and congestion/perf checks |
| L3-04a | L1 schemas, OWN-1 | P-04 spell/status family observations | Costs, targets, durations, stacking and limits |
| L3-04b | L3-04a | Spell/status family implementation | Seeded replay + source behavioral envelope |
| L3-05a | L2, OWN-1 | P-05 progression/loot/economy probes | XP allocation, item rules and failed transaction cases |
| L3-05b | L3-05a | Inventory/gear/loot/progression subsystem | Conservation checks and full/invalid inventory outcomes |
| L3-06 | L3-05 | Blacksmith/priest service family | Cost/timer/offer/repair/customisation parity and atomic rollback |
| L3-07 | L3-02/05 | Daimyo/reserves/death/revival flow | No stranded heroes, correct recovery and defeat paths |
| L3-08a | L1 maps, OWN-1 | P-06 quest/world-state family notes | Trigger/state graph and regression scenarios |
| L3-08b | L3-08a | Quest/world interaction family | Progression, revisit, save/reload and failure paths |
| L3-09 | L3 systems | Additional area/clan/ending content slice | Child inventory entries completed; no hardcoded first-map assumptions |
| L3-10 | L1-10, L3 state | Native save completeness + original importer family | Lost-state audit, rejected corruption and explicit compatibility limits |
| L3-11 | L1-02, L3 systems | Original menu/controller focus screen family | Every action reachable with pad; pointer reference unchanged |
| L3-12 | L3-11 | Menu-touch and modal/pause boundary audit | No touch-to-gameplay leakage; original solo pause matrix |
| L3-13 | All applicable L3 slices | Complete campaign and inventory audit | Every solo F-row/child entry validated; proxy budgets rerun for dense scenes |

Dependencies such as “L3-05” mean all sub-slices of that family. Solo gate requires
start-to-finish campaigns and all measured rules, not only a reachable final boss.

## L4 — presentation, media and real device

| Slice | Prerequisites | Single deliverable | Acceptance |
|---|---|---|---|
| L4-01 | L1-11, dependency decision | Audio decoder/mixer/stream family | Voice/music/effect rules, no underruns, bounded queues |
| L4-02 | L1-11, dependency decision | Video decoder/playback integration | Complete movie list, skip, cadence/sync and memory |
| L4-03 | L1-11, L3 UI | Font/localisation/screen family | Owner language glyphs/layout, no missing strings or input paths |
| L4-04 | L3-13 | GLES2/software visual and hit-selection audit | Transparency/order/UI differences recorded and fixed |
| L4-05 | L4-01–04, OWN-4 | VIM1S GLES2 budget run | §7 cold loads, dense scene, thermal soak |
| L4-06 | L4-05 | VIM1S software budget run | Same functional coverage, fallback performance/readability gates |
| L4-07 | L4-06 | Import/save/parser robustness and packaging audit | Synthetic malformed corpus, no copyrighted payload/dependency surprises |

Gate: required media, owner-language presentation and both real-device paths
pass. Optional codec availability cannot excuse silently missing cinematics.

## L5 — local coop, official NG+ and final parity audit

| Slice | Prerequisites | Single deliverable | Acceptance |
|---|---|---|---|
| L5-01 | L0-07, L3 systems, L1-14 | Four-player session/hero allocation | Continuous independent control; unique claims and AI boundaries |
| L5-02 | L5-01 | Leash/camera/portal/reserve integration in real areas | Every §5 edge case, per-tick visibility and collision assertions |
| L5-03 | L5-02, L3-11 | Four HUDs, services, pause and device recovery | All screens reachable; no cross-player focus or inventory corruption |
| L5-04 | L1-15, OWN-2, D-012 | Aklimovich v1.8 overlay importer and capability matrix | Hash/version/prerequisite failures; base mode survives absence; no game-file rewrites |
| L5-05 | L5-04 | Verified three-difficulty rules/content profiles | All tiers reflect authenticated data; missing tiers gated |
| L5-06 | L5-05 | NG+ unlock/carryover/reset and save branching | Completed source save intact; all carryover/reset fields tested |
| L5-07 | OPEN-013 owner disposition, L5-03 | Multiplayer coverage disposition audit | Original competitive/succession capabilities accounted for without networking |
| L5-08 | L5-03/06/07 | Cross-architecture coop/NG+ replay and endurance | ≥30-minute four-player scenarios, save/resume, no hash divergence |
| L5-09 | L5-08, OWN-4 | Final VIM1S dense coop/mod performance report | Both backends meet §7 including largest verified content profile |
| L5-10 | All mandatory gates | Feature ledger, release/legal/content audit | Every required row/child entry closed; blockers explicit, release contains only permitted material |

Missing Aklimovich v1.8 package files mean L5-04–06 cannot pass, even if absence handling
works. A parity-only build may be usable while the owner's full objective remains
unfulfilled. No networking is added to resolve OPEN-013. See BACKLOG for related
work that must be dispatched once its measured need is established.

## L6 — procedural endgame dungeons & D2 replayability (D-013)

Each slice has a ceiling of 35 tool calls.

| Slice | Prerequisites | Single deliverable | Acceptance |
|---|---|---|---|
| L6-01a | L5, L1-08 (OPEN-019), D-013 | Seeded dungeon-run schema, Base-Parity ruleset isolation guard, and documented `D-013` Depth/difficulty scaling & drop-rate profile tables (atop `D-012` v1.8 baselines) | Parity saves/hashes isolated. Saturating `uint32_t` Depth (`1..UINT32_MAX`) & Mastery and clamped saturating fixed-point scaling with zero wraparound. |
| L6-01b | L6-01a | Partitioned single-file atomic Endgame profile container spec & implementation (separate Softcore/Hardcore containers bundling clans, Shared Stash, Codex, and Hardcore Fallen Ledger, with exclusive per-partition OS `flock` on a dedicated, never-replaced per-partition sidecar lockfile (never the renamed container inode), a concrete binary layout, locked per-partition temp cleanup, and durable sync/retry/I/O-fault recovery) | Corrupt containers fail closed. Concurrent instances are rejected. Version checks enforce a strictly monotonic `(uint64_t generation, uint64_t revision)` pair, with both counters checked against `UINT64_MAX` and zero wraparound. Let `R = remaining_steps` before `(UINT64_MAX, UINT64_MAX)`. In Softcore, writable session admission and ordinary saves require `R >= 2` before writing, leaving at least `1` after the initial rename. Only the in-flight commit's single post-rename retry may reach `(UINT64_MAX, UINT64_MAX)`. If the initial rename or retry leaves `R < 2`, enter read-only mode immediately, even while directory sync is pending. Allow only the in-flight commit's single retry to finish and refuse further ordinary saves and writable admissions in-session and across restarts. Normal commits increment `revision`. Rollover increments `generation` and resets `revision = 1` while atomically carrying over all clans, stash, Codex, and Fallen Ledger intact, plus the unchanged `next_clan_id`, so reused revision numbers from an older generation can never pass a revision check. The Hardcore Fallen Ledger has a fixed maximum entry capacity within the VIM1S §7 memory budgets. In Hardcore, let `L = living_hardcore_clans`. Maintain the invariants `R >= 2 * L` and `L + fallen_ledger_entries <= max_capacity`, and fail closed as corrupt if a loaded container has `(L > 0 && R < 2 * L)` or `L + fallen_ledger_entries > max_capacity`. Each living clan reserves one Fallen Ledger slot and two steps for its live death commit and single post-rename retry. **Normal writable** (`R >= 2 + 2 * L`) admits writable sessions. Ordinary saves, including clan deletion, require `R >= 2 + 2 * L` before writing and leave at least `2 * L` after retry. New clan creation requires `L + fallen_ledger_entries < max_capacity`, `next_clan_id < UINT64_MAX`, and `R >= 2 + 2 * (L + 1)` before writing, leaving at least `2 * (L + 1)` after retry. If the initial rename or retry leaves `R < 2 + 2 * L'`, where `L'` is the resulting living-clan count, immediately enter death-only mode for `L' > 0` or read-only mode for `L' == 0`, even while directory sync is pending. Allow only the in-flight commit's single retry to finish. **Closing / death-only** (`L > 0` and `2 * L <= R < 2 + 2 * L`) refuses ordinary saves and new clans in-session and across restarts. It still admits locked death-only play sessions for surviving living Hardcore clans across restarts, so each can consume its reserved slot and two steps on a live death commit (`L -> L - 1`, preserving `R' >= 2 * (L - 1)`). **Read-only** (`L == 0` and `R < 2`) refuses all writable and death-only admissions. In Hardcore, `(UINT64_MAX, UINT64_MAX)` is reachable only by the last living clan's single post-rename death-commit retry (`L == 1` to `L' == 0`) or by an ordinary Hardcore save's single post-rename terminal durability retry when `L == 0`. Every Endgame clan receives an immutable `uint64_t clan_id` allocated monotonically from a persisted per-partition `next_clan_id` counter. Allocation checks against `UINT64_MAX` before advancing the counter and rejects exhaustion without wrapping to zero. IDs are never reused after deletion or death. Recovery retries retain the full pending save/death payload in memory. A pre-rename failure leaves on-disk `(g, r)` unchanged, so the retry writes from `(g, r)` to the next step. For a live Hardcore death commit, allow at most `3` automatic pre-rename write attempts. If they all fail, enter a blocking **Storage Write Fault** dialog offering ONLY user-triggered **Retry Commit** or **Quit Application**, with no return to menus or gameplay alive under D-004. After each successful `rename`, immediately advance the session's expected pair to the renamed pair. On a post-rename directory-sync failure, allow at most one full-rewrite retry per commit, writing a fresh atomic container from the renamed pair to the next step (at most `2` monotonic steps total per commit). If that single post-rename retry fails at any stage (temp write, file sync, rename, or directory sync), including at `(UINT64_MAX, UINT64_MAX)`, fail closed immediately as an unrecoverable offline storage fault under D-004 without wrapping, deadlocking the UI, returning to menus/gameplay alive, or allowing further commits or writable admissions in the current process until Quit Application (after restart, admission is derived solely from the valid persisted on-disk container under the D-004 trust boundary with no hidden secondary state file; for a post-rename Hardcore death retry failure, the renamed container already records the dead clan in the Fallen Ledger), and for a live Hardcore death commit enter the terminal **Unrecoverable Storage Fault** dialog offering ONLY **Quit Application** (no Retry Commit, since the post-rename retry allowance is exhausted). Fault-injection tests must cover both pre-rename failures and post-rename directory-sync failures and verify that retries never discard pending death records and cannot trigger wrong-version rejection. Unit and fault-injection tests cover commit, recovery, rollover, and lock exclusion across atomic container replacement. |
| L6-01c | L6-01b | Full canonical Endgame mid-run checkpoint (`ARCHITECTURE.md` Save strategy + persisted Terrorized rotation clock + `tod_rng_save` `4 × uint64_t` per stream) and memory-only replay snapshot isolation | Verify checkpoint completeness and bit-identical state after save/reload and mid-run resume against synthetic harness state. The live-system round-trip gate is deferred to `L6-09`. Before playback, verify that the replay header's recorded ruleset ID and VFS content fingerprint match the currently mounted immutable base and D-012/D-013 content layers. Fail closed on mismatch per the `ARCHITECTURE.md` Replay header contract. Enforce bounded header and section lengths, supported versions, matching ruleset and content fingerprints, embedded snapshot checksums (clan, Shared Stash, Codex, and checkpoint when present), checked size arithmetic rejecting multiplication/addition overflow, and explicit decoded-state quotas on all decoded counts and dimensions (map width/height/tiles, floor/room counts, entities, affixes, items, stash/Codex entries, and pending events) within VIM1S §7 memory budgets before allocating buffers or entering simulation. Before allocating buffers or entering simulation, use overflow-checked summation to enforce an aggregate replay memory ceiling within VIM1S §7 memory budgets across all replay allocations combined, including decoded initial snapshots, the mid-run checkpoint when present, the decoded command stream, and playback buffers. Reject replays whose individually valid sections together exceed the aggregate ceiling. Before entering simulation, require semantic validation of decoded snapshots and checkpoints, including in-bounds coordinates against decoded map/floor geometry, valid walkable/room/floor indices, valid non-dangling entity/item/affix/stash/Codex/event cross-references, no duplicate active IDs, and valid RNG stream state. Validate the recorded command stream structurally and semantically before entering simulation, or validate each streamed chunk before dispatch while enforcing stream-wide limits and ordering across chunks. Require bounded total and per-tick command counts, monotonically non-decreasing tick order across commands and chunks anchored at the header/checkpoint start tick, valid player/seat indices matching the embedded coop session setup and active roster, and valid command opcodes and payload bounds. Enforce an explicit maximum replay tick span (`final_tick - start_tick`) and a total simulated tick budget. Use overflow-checked integer arithmetic to validate the declared header/end tick and every command tick delta relative to `start_tick`. Require `start_tick <= command_tick <= final_tick` for every recorded command. Fail closed on any command with `command_tick < start_tick` or `command_tick > final_tick`, or any overflowing command tick, before simulation or before dispatch for streamed chunks. Verify these checks, including overflowed counts, out-of-quota dimensions, dangling references, out-of-bounds coordinates, aggregate-budget exhaustion, excessive or overflowing replay tick spans, commands after `final_tick`, and malformed, out-of-order, or invalid-player command streams, with synthetic malformed and oversized replay tests (OPEN-017 / B-014). Every Endgame replay header, for both fresh runs starting with existing clan gear and stash and mid-run resumed runs, embeds the ruleset ID and VFS content fingerprint, the initial run/world configuration (`64-bit world seed`, difficulty tier, quest toggle, NG+ cycle, Depth/Waystone parameters, logical viewport, and coop session setup), the complete initial active clan, hero, gear, and Mastery snapshot, the partitioned Shared Clan Stash with checksum, the Codex, and initial `tod_rng_save` stream states and Terrorized rotation state. Hardcore headers embed only the active replay clan's initial alive/fallen status (O(1) memory), with no multi-clan Fallen Ledger loaded into replay memory. Mid-run resumed recordings additionally embed the full canonical mid-run simulation checkpoint (dungeon seed/floor/layout, world/quest state, entities/affixes/items, and pending events). Replay playback uses embedded replay-header snapshots and immutable hash-verified VFS content with zero live mutable profile/lock I/O. |
| L6-02 | L6-01a, L1-08 (OPEN-019) | Non-destructive runtime world entrance hooks (caves, portals, houses/shrines) and atomic solo/4p-coop dungeon transition & return portals | Zero source-file edits; §5.3 group transition & visibility invariants pass |
| L6-03 | L6-02, L1-08 (OPEN-019) | Biome procedural layout generator (tile/room synthesizer OR multi-floor Endless Realm quad stitcher + `.rex`/`.lex` prop/chest/shrine placement) | Walkability, collision, lighting, and 4p leash invariants pass for seeded runs |
| L6-04 | L6-03, L6-01c | Champion/Elite procedural affix engine, saturating `uint32_t` Depth with no wraparound, and Terrorized campaign regions that rotate on a persisted deterministic simulation-tick/reset clock with zero wall-clock dependence | Rotation reproduces identically across save/reload and replay using the complete simulation checkpoint in L6-01c. Affixes are deterministic per seed. Stat and drop scaling uses saturating fixed-point arithmetic clamped to documented safe ceilings and matches the L6-01a scaling curves and drop-rate profiles (atop D-012 v1.8 baselines). |
| L6-05 | L6-01a, L6-04 | Repeatable solo/co-op world/boss instance resets (Easy/Med/Hard, Quests toggle) + Boss Portal Keys/Waystones with rolled dungeon modifiers | Clean instance reset preserves hero/clan gear, immutable clan IDs, and the partition's `next_clan_id` unchanged. Waystone modifiers are deterministic. |
| L6-06 | L6-01b, L6-01c, L3-06 | Endgame-only Native Shared Clan Stash (strictly partitioned between Softcore and Hardcore inside L6-01b containers) & Blacksmith/Shrine Horadric-style component transmutation / crafting / reforging recipes (atop Aklimovich v1.8) | Clan and Shared Stash updates commit atomically together in the partitioned container under `L6-01b` lock/revision checks; item conservation checks pass; replay uses embedded snapshot per `L6-01c` |
| L6-07 | L6-01b, L6-01c, L3-11 | Optional loot highlight/filter (Hold-Alt / pad button) & persistent Unique/Component Collection Codex (partitioned Softcore vs. Hardcore inside L6-01b containers) | Controller & pointer parity; Codex persisted atomically as profile discovery metadata only (never feeds RNG/drops); replay uses embedded snapshot per `L6-01c` |
| L6-08 | L6-01b, L6-01c, L6-04/05/06 | Pinnacle Uber Boss key-fragment portals, optional saturating `uint32_t` post-cap Mastery progression, and opt-in Hardcore/Ironman clan mode | Fragment gates, Mastery caps/resets, and Fallen Ledger permadeath enforced. Loading rejects any Hardcore clan whose immutable `clan_id` is in the Fallen Ledger. Resets preserve IDs and deleted slots never recycle them, so neither can bypass or collide with the ledger. Live Hardcore death immediately invokes the synchronous `L6-01b` atomic container commit of `clan_id` and clan state before returning to menus. After at most `3` automatic pre-rename write attempts under `L6-01b`, continued pre-rename failure opens a blocking **Storage Write Fault** dialog offering ONLY user-triggered **Retry Commit** or **Quit Application**, with no return to menus or gameplay alive. The pending death remains in memory, and the player cannot return to menus or gameplay alive. A post-rename directory-sync failure allows at most one full-rewrite retry per commit (at most `2` monotonic steps total). See `L6-01b` for Softcore and Hardcore step budgets, partition modes, and `(UINT64_MAX, UINT64_MAX)` reachability. In Hardcore closing mode (`L > 0` and `2 * L <= R < 2 + 2 * L`), locked death-only play sessions remain admissible for surviving living clans across restarts. If that single post-rename retry fails at any stage (temp write, file sync, rename, or directory sync), fail closed immediately as an unrecoverable offline storage fault under D-004 without wrapping, deadlocking the UI, returning to menus/gameplay alive, or allowing further commits or writable admissions in the current process until Quit Application (after restart, admission is derived solely from the valid persisted on-disk container under D-004; for a post-rename Hardcore death retry failure, the renamed container already records the dead clan in the Fallen Ledger), and for a live Hardcore death commit enter the terminal **Unrecoverable Storage Fault** dialog offering ONLY **Quit Application** (no Retry Commit, since the post-rename retry allowance is exhausted). An abrupt process crash (`SIGKILL`/fatal crash), power loss, permanent hardware/read-only filesystem failure prior to durable death commit, choosing Quit Application in the pre-rename Storage Write Fault dialog without a successful Retry Commit (exiting without modifying disk, with no hidden secondary shadow file), or manual external local file replacement can allow reloading the last durable pre-death profile. D-004 accepts this offline single-player storage trust boundary (no remote server or DRM). Replay Hardcore death updates in-memory state only per `L6-01c`. |
| L6-09 | L6-02..08, OWN-4 | Full 4-player co-op + VIM1S §7 endurance/RSS/fps benchmark & parity-isolation release audit for L6, plus the final end-to-end save/reload, mid-run resume, and cross-architecture replay round-trip gate across all live `L6-02`–`L6-08` dungeon, rotation, and progression systems | Real VIM1S GLES2/software budgets pass; Base Parity Mode unaffected. All live systems pass the round-trip gate with bit-identical state across save/reload, mid-run resume, and cross-architecture replay |

**Gate.** L6 is opt-in post-L5 content gated on L1-08 (`OPEN-019`) and meeting
the VIM1S §7 budgets in [MASTER-PLAN.md](docs/plan/MASTER-PLAN.md).
