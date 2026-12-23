# Backlog — tagged work after initial milestones

2026-11-17. This is a future dispatch queue, not permission to expand scope.
Every item inherits [MASTER-PLAN](docs/plan/MASTER-PLAN.md) acceptance criteria and
[ROADMAP](ROADMAP.md)'s ≤35-call single-writer slices. “Blocked” means missing
evidence; no speculative replacement feature is authorised.

| ID / tags | Work and completion evidence | Gate / dependency |
|---|---|---|
| B-001 `[RE][AI][P0]` | Expand P-02/03 to every companion role and enemy/boss behavior; held-out cases and deterministic operation counts | Mandatory L3; OWN-1, OPEN-016 |
| B-002 `[RE][COMBAT][P0]` | Damage/resistance/status precedence and animation-event boundaries, including simultaneous death/cast cases | Mandatory L3; P-03/04 |
| B-003 `[CONTENT][P0]` | Complete per-clan/area/quest/ending census; attach discovered child counts to F-02/20/23 | Mandatory L1/L3; OWN-1 |
| B-004 `[SAVE][P0]` | Original save version/locale matrix and unknown-field accounting; importer rejection/round-trip strategy | Mandatory L3; OPEN-010 |
| B-005 `[COOP][P0]` | Narrow passages, knockback, revival, map exits and original saves with separated heroes | Mandatory L5; OPEN-014 |
| B-006 `[COOP][SCOPE][P0]` | Resolve competitive clan/succession parity versus cooperative one-screen policy in an owner decision | Release blocker OPEN-013; no network workaround |
| B-007 `[NG+][INTEGRATION][P0]` | Aklimovich v1.8 + Patch 1.3.2: verify unpacked-tree hashes per D-012, complete 1.3.2 Wise payload diff, and implement runtime overlay loader | Content resolved by D-012; package & tier hashes staged in manifests/mods-staging.sha256 (2026-11-17), unpacked-tree verification & 1.3.2 diff pending |
| B-008 `[NG+][SAVE][P0]` | Authenticated unlock/carryover/reset matrix for all three tiers, immutable content fingerprints and source-save preservation | Mandatory L5; B-007 |
| B-009 `[INPUT][P0]` | Four-pad identity, reconnect, mixed mouse/pad, text entry and complete screen navigation | L3/L5; F-38/40 |
| B-010 `[TOUCH][P0]` | Gesture cancellation through menu transitions; synthetic mouse filtering and world/HUD-action rejection | L0/L3; F-39 |
| B-011 `[MEDIA][P0]` | Exact codec/track inventory, full cutscene chain, skip/sync and decoder licence/size decision | L4; OPEN-011 |
| B-012 `[UI][LOCALE][P0]` | Font metrics/encoding/localised assets and original regional differences | L4; OWN-1, OPEN-012 |
| B-013 `[PERF][VIM1S][P0]` | Record working Linux image/backend; dense AI/spell/coop benchmarks on real device | L4/L5; OWN-4, OPEN-015 |
| B-014 `[SECURITY][FMT][P0]` | Synthetic malformed LOT/XML.BIN/S8/map/save corpus; overflow, path escape and expansion bounds | L1 onward; no game-byte fixtures |
| B-015 `[REPLAY][P0]` | Cross-arch/compiler/render cadence/save-boundary matrix; stable PRNG and pending AI work | L0 onward; ARCHITECTURE contract |
| B-016 `[CONTENT][PATCH][P1]` | Edition and language patch applicability, deliberate compatibility profiles, regression versus unintended bug fixing | L1/L3; OPEN-002/005 |
| B-017 `[PERF][CACHE][P1]` | Investigate atlas/chunk/audio cache tuning from measured misses; preserve visible ordering and game rules | After first profile; §7 budgets |
| B-018 `[LEGAL][DOCS][P1]` | Correct bootstrap attribution in AGENTS/LEGAL in a separately scoped edit using survey sources | OPEN-001; outside this seven-file pass |
| B-019 `[IMPORT][P1]` | Installer extraction support only after OWN-1 identifies packaging; justify any external tool dependency | L1; prefer owner-installed-tree path until then |
| B-020 `[RE][ECOSYSTEM][P1]` | Recheck public format/new-port leads before each major RE phase; bounded negative findings only | Facts/URLs/licences; never import source/data |
| B-021 `[ENDGAME][D-013][P1]` | Procedural dungeon generator & non-destructive cave/portal/house/shrine entrances (`OPEN-019` branch, atomic §5.3 co-op transitions) | L6-02/03; L1-08, OPEN-019 |
| B-022 `[ENDGAME][D-013][P1]` | Elite/Champion procedural affixes, saturating uint32_t Depth (1..UINT32_MAX) scaling, rotating Terrorized regions, repeatable world/boss resets & Waystone keys | L6-04/05 |
| B-023 `[ENDGAME][D-013][P1]` | Native Shared Clan Stash & Blacksmith/Shrine component transmutation / Cube recipes atop Aklimovich v1.8 | L6-06 |
| B-024 `[ENDGAME][D-013][P1]` | Optional loot highlight/filter, persistent Holy Grail Collection Codex, Pinnacle Uber portals, post-cap Mastery & opt-in Hardcore mode | L6-07/08 |

P0 denotes a mandatory parity/owner-requirement gate, not optional polish. P1 is
sequencing priority, not permission to omit an established original capability.
New findings become inventory children before implementation.

The owner approved procedural endgame dungeons and D2-style replayability
systems under D-013 as opt-in L6 content isolated from Base Parity Mode.
Online/LAN transport, accounts, matchmaking, split screen, touch gameplay,
unapproved balance changes, fan-mod substitution, new story campaigns,
editor/mod SDK, extra platforms, and public replay-sharing remain excluded.
Any new addition requires owner approval and a DECISIONS entry first. Original
features discovered later are recorded and reconciled with the binding scope.
