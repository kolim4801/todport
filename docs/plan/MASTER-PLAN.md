# throne-of-darkness — Master plan

As of **2026-12-06**, the **L2** playable slice is verified on the host.
**L5** four-player couch co-op, the **D-012** Aklimovich v1.8 runtime overlay,
and **L6** opt-in procedural dungeons with a partitioned profile container
are implemented and host-verified. **L3** full campaign content and AI,
**L4** media, and real-content VIM1S device gates remain open.
The §7 budgets are gates for L2+ real content. Binding documents are
[contributing guidelines](../../CONTRIBUTING.md), [LEGAL](../../LEGAL.md), and [decisions](../../DECISIONS.md).
Evidence is in the [research survey](../formats/research-notes.md) (S01–S19).

## 0. Scope and evidence rules

- Fresh C11/SDL2 engine for Linux x86_64 and ARM64; minimum Khadas VIM1S.
- Full source-game feature coverage, subject to the explicit local-only multiplayer
  override. Original-copy behavior plus §1 form the parity source of truth.
- Only authorised additions: controller access to every screen; touch for menus
  only; up to four humans, continuously controlling distinct heroes on one screen,
  with mandatory boundary guard; NG+ and three difficulties via the **Aklimovich
  Overhaul & Balance Patch v1.8** (owner decision 2026-11-17, D-012 — the mod IS
  the difficulty content; seamless first-class integration, zero modification of
  original game files); and opt-in procedural endgame dungeons via caves, portals,
  and houses/shrines plus D2-style replayability systems in L6 (D-013), isolated
  from Base Parity Mode with zero game-file edits. Mouse/keyboard remains the
  reference. No networking stack.
- No extra content beyond D-012 and D-013, balance overhaul of base mode, gameplay touch, aim
  assist, split screen, online services or additional platforms are silently authorised.
- Web survey corrects the historical attribution to CLICK / Sierra, with current
  GOG rights notice naming Activision Publishing (S01–S06). OPEN-001 records the
  conflict with bootstrap text and remains open. For **OWN-1**, the GOG 1.2.18 EN installed tree and
  `Manual.pdf` are staged in `manifests/gog-1.2.18-en-installed.sha256` (2026-11-17), while
  **patch history notes and representative owner saves remain pending** and are required for
  `OPEN-010` / `L1-10` save and version parity validation.
- No authenticated official NG+ mod set exists (survey finding); the owner resolved
  content provenance on 2026-11-17 (D-012): the Aklimovich v1.8 fan overhaul
  supplies the three difficulty tiers and NG+ flow. The 1.3.2 prerequisite applies.
  Parity mode stays fully usable when the mod layer is absent.

## 1. Feature inventory — parity source of truth

This is an exhaustive **coverage ledger for investigation**, not a declaration
that every listed behavior has been verified. `V` = public source supports the
feature family, edition details need OWN-1; `Q` = explicit question, implement only
if observed; `A` = approved addition; `X` = original capability affected by the
local-only override. No row is implemented. Every Q needs a measured answer or a
documented not-present finding before the content gate. Every discovered menu,
item, spell, map, enemy, quest and ending must get a child entry/count in this
ledger at L1/L3; never treat this bootstrap list as a complete extracted catalogue.

Public anchors: party/AI and retail multiplayer S03; control/progression/service
families S05; real-time presentation S13; patch-specific differences S08; fan-mod
claims S12 are **not** baseline rules. References below point to the survey's URLs.
Detailed questions are proposed probes, not assertions of undocumented features.

| ID | Coverage / what must be established | Evidence/state | Delivery / probe |
|---|---|---|---|
| F-01 | New/load/quit/options/credits, tutorial and all navigation/error paths | V S05 | L1 census; L3 |
| F-02 | Mori/Oda/Tokugawa/Toyotomi clan selection, campaign paths, starting roster and differences | V S14; exact paths Q | L1/L3, OPEN-002 |
| F-03 | Seven-hero roster, four deployed; reserve exchange and leader switching | V S03/S05 | L2/L3, P-02 |
| F-04 | Leader/Archer/Brick/Ninja/Wizard/Swordsman/Berserker: equipment, growth, roles and spell access | V S13; exact rules Q | L3, P-02/04 |
| F-05 | Mouse travel/target selection, held actions, movement cancellation | V S05; timings Q | L2, P-01 |
| F-06 | Real-time combat; pause, menu freeze and order-while-paused semantics | V real-time S13; pause Q | L2/L3, OPEN-005, P-01 |
| F-07 | Tactics/roles editor, formation facing, retreat and command precedence | V S05; arbitration Q | L3, P-02 |
| F-08 | Companion AI, potion use and response to manual override | V S05; thresholds Q | L3, P-02/03 |
| F-09 | Melee/ranged attacks, hit timing, attack-in-place, weapon switching | V S05; formulas Q | L2/L3, P-03 |
| F-10 | Damage, accuracy, defence, criticals if present, resistances, death ordering | Q exact mechanics | L3, P-03 |
| F-11 | Ki, spell trees, prerequisites, costs and elemental interactions | V S05; all entries Q | L3, P-04 |
| F-12 | Projectile, area, summon, passive/active spell and status lifecycles | Q full classification | L3, P-04 |
| F-13 | Experience sharing, stats, level-ups, caps and progression persistence | V S05; formulas Q | L3, P-05 |
| F-14 | Inventory/equipment/belt, stack/transfer/drop/pickup, full-inventory outcomes | V S05; edge cases Q | L2/L3, P-05 |
| F-15 | Loot selection, rarity, unidentified/cursed items, durability and gold | V S05; tables Q | L3, P-05 |
| F-16 | Blacksmith repair/make/customise/give and component combinations | V S05 | L3, P-05 |
| F-17 | Priest services, offerings and service costs/timers | V S05; transaction rules Q | L3, P-05 |
| F-18 | Daimyo reserve recovery, teleportation and resurrection | V S05; restrictions Q | L3, P-02/05 |
| F-19 | Party defeat, recovery, loss/retry and ending transitions | V S05; exact paths Q | L3, P-05/06 |
| F-20 | Castles, wilderness, caves/dungeons, mountain/final areas; all map variants | V S05/S13; catalogue Q | L1/L3, OPEN-009 |
| F-21 | Walkability, doors, height/layer changes, collision, pathing and occlusion | Q exact models | L2/L3, P-01/03 |
| F-22 | Chests, destructibles, traps, shrines and portal discovery/use | V S05; catalogue Q | L3, P-06 |
| F-23 | Campaign/personal quests, NPC interaction, triggers, rewards and fail states | V S05/S08 | L3, P-06 |
| F-24 | Enemy roster, perception, pursuit/leash, group tactics and boss phases | Q complete behavior | L3, P-03/06 |
| F-25 | Automap, explored state, quest log, notifications and hover information | V S05/S08 | L3, P-06/07 |
| F-26 | HUD, character/status views, text layout, portraits and cursor feedback | V S05 | L2/L3, P-07 |
| F-27 | Original bindings, remapping, targeting and repeated key behavior | V S05/S08 | L1/L3, P-07 |
| F-28 | Save/load/quick paths, character/clan/world state and version compatibility | V S05/S08; layout Q | L1/L3, OPEN-010 |
| F-29 | Effects, music, voices, ambience, mixing, interruption and volume controls | V S05; catalogue Q | L4, OPEN-011 |
| F-30 | Intro/interstitial/ending video, skip, sync and subtitles if present | V video S05; catalogue Q | L4, OPEN-011 |
| F-31 | All edition languages, fonts, glyphs, encodings and regional changes | Q owner edition set | L1/L4, OPEN-012 |
| F-32 | Resolution, scaling, brightness, audio/video settings and persistence | Q exact original options | L1/L4, P-07 |
| F-33 | LAN/online routes, local/server characters, eight retail humans | X S03/S05 | Record exclusions D-004; no network implementation |
| F-34 | Shared castles and human-to-hero allocation, join/leave and persistence | V S05; allocation Q | L1/L5 local mapping, P-08 |
| F-35 | Competitive clan/castle play, Dark Warlord succession | X S05/S13 | OPEN-013; preserve evidence, resolve coverage |
| F-36 | Beta Coop/Quests options and reported 35-player selection | V/X S08; edition Q | L1 applicability; L5 permitted local behavior |
| F-37 | Original difficulty controls and patch-specific bugs | Q S08 discrepancy | OPEN-005; no invented scaling |
| F-38 | Controller access to all gameplay actions and every screen | A D-003 | L0/L3/L5 |
| F-39 | Menu-only touch with no synthetic gameplay clicks | A D-003 | L0/L3 |
| F-40 | Four-human continuous control, independent HUDs, shared camera/leash | A D-003 | L0 prototype/L5 |
| F-41 | Aklimovich v1.8 overlay import (D-012), three difficulty tiers and NG+ progression | A D-012 | L1 manifest/L5 |
| F-42 | Non-destructive additional world entrances (caves, portals, houses/shrines) and atomic solo/4p-coop dungeon teleportation | A D-013 | L6-02 |
| F-43 | Seeded multi-floor procedural dungeon / Endless Realm generator (OPEN-019 branch) and saturating uint32_t Depth (1..UINT32_MAX) scaling | A D-013 | L6-03/04, OPEN-019 |
| F-44 | Repeatable solo/co-op world/boss instance resets (Easy/Med/Hard, Quests toggle) and rotating Terrorized campaign regions | A D-013 | L6-04/05 |
| F-45 | Champion/Elite monster packs with procedural affixes and Boss Portal Keys/Waystones with rolled dungeon modifiers | A D-013 | L6-04/05 |
| F-46 | Native Shared Clan Stash / Vault and Blacksmith/Shrine Horadric-style component transmutation, rerolling, and socket reforging | A D-013 | L6-06 |
| F-47 | Optional loot filter/highlight (Hold-Alt / pad button) and persistent Unique/Component Collection Codex (Holy Grail) | A D-013 | L6-07 |
| F-48 | Pinnacle Uber Boss key-fragment portals, optional post-cap Mastery progression, and opt-in Hardcore/Ironman mode with Base Parity isolation | A D-013 | L6-01a/01b/01c/08 |

**Closure rule:** each V/Q row requires edition/hash, observation or format note,
implementation slice and acceptance evidence. An X row requires explicit scope
disposition, not a false “implemented” mark. F-35 remains open until the owner
resolves the tension between full feature parity and local cooperative play only.
L5 cannot be called full completion with unresolved inventory rows.

## 2. RE methodology and threat model

### 2.1 Evidence pipeline

1. OWN-1: inventory an owner-provided copy without modifying it; distinguish base,
   patch, language, optional content and generated user files. Preserve installer
   and installed-tree SHA-256 manifests, with acquisition/version provenance.
2. Black-box first: walk all menus, exercise each action from a reproducible save,
   observe controlled changes, compare paired saves privately, measure timing.
3. Work one format or behavior at a time. Record byte-layout facts in prose/table
   form: sizes, offsets, endianness, bounds, invariants, uncertainty and provenance.
   Avoid reconstructing original control flow or function-by-function pseudocode.
4. Disassembly only when observation cannot answer a specific question. Keep
   tools, private notes and all binary/decompiler outputs outside the repository.
   Write a fresh factual specification before implementing new C code.
5. Implementers use reviewed prose specifications and synthetic fixtures. An
   implementer who has inspected original implementation material must disclose
   that exposure; do not claim an organisationally independent two-team clean room
   when one agent does both roles. No concurrent writers or delegated RE here.
6. Every finding records original version, scenario, repetitions, observations,
   competing explanations, tolerance and OPEN closures. Separate observation,
   inference and design policy. A source conflict reopens the affected row.

### 2.2 Contamination and input threats

| Threat | Required control |
|---|---|
| Tool code carries ripped assembly | Read descriptions only; CTPAX-X warning is recorded in the survey; no copying or linking original/community implementation |
| Decompiler output enters prose or tests | Reject pseudocode, source-shaped transliterations, binary snippets and reconstructed function bodies in review |
| Fixtures expose game expression | Prefer wholly synthetic structures. Private derived dumps only where necessary under LEGAL §5; never game assets, public repository content or release artefacts |
| Logs/screenshots/saves leak assets or account data | Private evidence location; repository holds hashes, numeric findings and fresh prose only |
| Malformed LOT/save/mod input | Overflow-safe bounds, decompression caps, path traversal/symlink rejection, duplicate-name policy, resource quotas and no executable loading |
| Mistaking a mirror or checksum for permission | Provenance + original terms before manifest trust; never redistribute packages |
| Unmeasured sim guessed from appearances | Differential behavioral probes and held-out scenarios before parity claims |

### 2.3 Deep simulation and AI programme

This is the principal schedule risk, not a final tuning task. Fund it across L1,
L2 and **multiple L3 slices**. Separate timing, decision policy and data constants.
Change one variable at a time, repeat stochastic cases, and compare distributions
when original RNG state cannot be controlled. No expectation of matching its
hidden RNG sequence; the new engine must reproduce its own seeds exactly.

| Probe | Controlled experiments | Evidence / acceptance |
|---|---|---|
| P-01 Time and movement | Measured routes, diagonals, obstacle corners, held/released input, pauses/menu states at several render rates | Speed and event-time envelopes; no render-rate-dependent sim; determine tick/time quantisation rather than assume original rate |
| P-02 Party control | Same encounter with each leader, role priority, tactic/facing, retreat, reserve swap; conflicting AI/manual orders | Who receives orders, when AI resumes, formation assignment and path decisions; no hero stolen from a human |
| P-03 Combat and enemy AI | Fixed equipment; range, facing, LOS, target swaps, interrupts, pursuit, flee/return, potion thresholds, simultaneous hits | Damage/hit distributions and ordered transitions; test hidden boundary cases, not just aggregate win rate |
| P-04 Spells | Each family against resistant/immune targets; concurrent casts, summons, expiry, reapplication and death | Ki cost, prerequisite/state rules, duration/stacking and event timing; full spell catalogue eventually covered |
| P-05 Economy/progression | Isolated kills, shared kills, transactions, full inventories, repairs, offerings, death/revive, save/reload | Experience/currency/item conservation and measured costs; rollback on failed transactions |
| P-06 Campaign/world | Trigger ordering, revisit, portal activation, area exits, boss deaths, fail/retry, individual hero quests | Quest state graph, spawn persistence, complete path to each ending; no softlocks |
| P-07 UI/input | Binding census; all mouse actions and menu modal states | Behavior matrix includes focus, pause and cancellation; independent controller/touch coverage |
| P-08 Multiplayer allocation | Owner reference sessions with shared castle enabled/disabled and applicable patch options | Actor ownership, deployment, loot/XP, death and persistence; no network code carried into the port |

Define tolerances from observed resolution/variance before evaluating the port.
Use separate tuning and held-out cases. Reference sessions needing extra legal
installations/hardware are OWN-3; do not invent online observations from dead or
unavailable services. Synthetic tests can validate our invariants while that is blocked.

## 3. Engine architecture proposal

The [architecture document](../../ARCHITECTURE.md) defines contracts. Planned map:

| Module | Responsibility |
|---|---|
| `src/core` | Fixed-step scheduler, bounded allocators, IDs, explicit RNG streams, logging, canonical serialisation and hashes |
| `src/platform` | SDL2 lifecycle, Linux paths/files, clocks, device detection and platform services |
| `src/render` | Ordered sprite/tile/UI draw lists; SDL2 GLES2 and software backends, bounded caches |
| `src/fmt` | Checked LOT/S8/XML.BIN and later level/save/media readers from new specifications |
| `src/sim` | Heroes, world, combat, spells, items, progression, quests and authoritative coop/session state |
| `src/ai` | Companion tactics, enemy decisions and incremental deterministic pathfinding |
| `src/ui` | Original screens and HUD; multi-player focus, service transactions, menus-touch |
| `src/input` | Device-to-player binding and commands; mouse reference; controller navigation and targeting |
| `src/vfs` | Verified immutable content layers, case/collision policy and path-safe import |
| `src/audio` | Bounded mixer/stream queues; music, voices, effects; events from the sim |

No `net` module. C11, SDL2, CMake + Ninja, clang/gcc; no Python/C++ core. Other
dependencies require a written size/licence decision before introduction.

Rendering uses one ordered 2D submission API, initially targeting an 800×600
logical canvas (copy validation pending). ARM requests SDL2 `opengles2`, reports
the actual selected driver, and falls back to SDL2 `software` [S19 in survey].
Never require GLES3 features. Bound decoded sprite caches, atlas/upload size,
map chunks, audio buffers and outstanding decode jobs; do not expand every LOT
into RAM. Sprite pivots, overlap, palette/blending and hit masks are RE questions.

Use a provisional **30 Hz fixed simulation tick** for the synthetic L0 harness,
subject to P-01 validation before real-content timing freezes (OPEN-018). Rendering may
interpolate at a different rate. Sim uses integer/fixed-point coordinates and
explicit rounding/overflow policy; floating point stays in presentation. All RNG
is seeded, stream-separated and serialised. Sort entity/command/event iteration;
never depend on pointer/hash-map order, wall-clock time, audio callbacks or worker
completion order. AI work budgets use deterministic operation counts. No dropping
simulation ticks to hide performance failures.

Media: identify actual containers/codecs under OWN-1 before adding decoders.
Manual evidence supports investigating Bink and Miles/MP3 (survey §4), not reusing
their binaries. Evaluate small fresh readers or an optional runtime decoder
library through a dependency decision; no codec library is approved by this plan.
Video must have bounded decode buffers, original skip semantics and audio sync.
Missing optional decoders yield a clear capability error; skipping required
movies/audio is not a passed parity gate. No static LGPL linkage (LEGAL §6).

## 4. Input workstreams

**Reference:** transcribe the owner's bindings and interaction semantics as facts,
including hold/repeat, contextual targeting, hover, drag/drop, modifiers and
escape behavior. All devices produce the same validated domain commands; device
identity cannot alter damage, hit rules, spell costs or AI policy.

**Controller:** provide movement/target cursor, target selection, attacks/spells,
hero selection, tactics, belt, inventory/forging, map/quests, text entry, saving
and settings. Concrete mappings follow the census. Focus navigation and an
on-screen text-entry mechanism must reach every original function with one pad;
four pads must remain distinct. Controller targeting gets no unapproved aim
assist. Verify deadzones, disconnect/reconnect and focus restoration.

**Touch for menus only:** route taps, scroll and menu drag solely through an
explicit UI allowlist. Consume SDL touch-generated mouse events before gameplay
mapping. A menu closing mid-gesture cancels that gesture; a finger touching the
world or an in-game action HUD control emits no movement/attack/cast command.
Keyboard/mouse or pad remains necessary for gameplay. Test real and synthetic
mouse events separately to avoid suppressing the actual mouse.

## 5. Local couch coop — four humans, one screen

### 5.1 Ownership, camera and UI

Proposed policy within D-003: one session, one world, one authoritative sim, one
shared viewport. Each joined player owns one live/deployed hero continuously;
unassigned heroes use the original AI policy. Explicit switching can claim only
an unowned eligible hero. Ownership changes are atomic tick commands; no duplicate
claims, leader-only input multiplexing or forced AI control of a human hero.

The lowest joined player slot initially owns the camera. Camera ownership and
original party commander are separate state. A request/accept action transfers
the camera at a tick boundary; simultaneous accepted requests use ascending slot
ID. On owner death/disconnect, choose the lowest connected slot with an eligible
deployed hero. With none, preserve a stable view while resolving revival/defeat.
Camera hand-off never changes hero ownership.

Every player gets labelled status for their own hero: health, Ki, identity,
selected action and critical status, plus a camera-owner marker. Keep the action
area readable at the minimum canvas. Inventory/service views bind to the owning
hero; common resources use atomic transactions. A shared modal UI cannot take
another player's hero selection. Proposed coop menu/disconnect policy is a
session-wide pause with explicit resume; reproduce measured solo pause semantics
separately (OPEN-005). This is a couch coordination policy, not claimed original
pause behavior.

### 5.2 Mandatory screen-boundary guard

Use the **logical visible gameplay rectangle**, excluding permanent HUD and
letterboxing, never physical window pixels. Let projection `P` map world ground
coordinates to that rectangle before camera translation. Let `c` be camera
translation and `q_i = P(x_i) - c` the projected ground anchor of hero i.

For each hero define safe bounds `R_i = [l_i,r_i] × [t_i,b_i]`: inset the gameplay
rectangle by an explicit safety margin and that hero's maximum visible sprite
extent (including current animation height). Freeze the margin in logical pixels
in the content profile after readability tests; visual viewport resizing must not
change the logical sim bounds during a running replay.

For a non-owner proposal `x*`, calculate `q* = P(x*) - c`; clamp each component to
`R_i`, inverse-project to a candidate ground position, then sweep from the previous
position against world collision **and the screen bounds together**. Accept only
a reachable position in both sets. If no advance is feasible, retain the previous
valid position. Use deterministic fixed-point arithmetic and tie breaking. This
is an invisible movement constraint, not a teleport through walls. Apply it to
path destinations, knockback and scripted movement as well as direct input.

Camera movement must also preserve visibility. For fixed hero positions, allowed
camera x is the intersection over active humans of
`[P(x_i).x - r_i, P(x_i).x - l_i]`, likewise y. Clamp the owner's desired camera
position into that intersection and map limits. If the owner's proposed movement
would make the intersection empty, restrict that movement too: an owner cannot
drag the camera away and strand others. Solve motion/camera constraints in a
fixed documented order; post-step validate all human heroes. No visible frame may
be presented with a living active human outside its safe rectangle.

### 5.3 Splits, transitions and failure cases

If players head down different branches, the leash stops further separation.
Hand-off changes who guides travel but does not relax bounds: transfer to a
requesting visible player, keep the current camera valid, then pan only inside
the feasible intersection as the party regroups. Do not zoom out without limit,
split the screen, auto-teleport trailing heroes, or leave them off-screen.

Separate map instances cannot fit in one viewport. Area exits and portal travel
therefore require a group transition: collect consent/readiness, validate eligible
heroes, load destination, assign collision-valid nearby spawn positions and commit
atomically. If positions cannot fit, retain the current area and explain the
blocked transition. Reserve/respawn arrivals obey the same placement constraint.
Imported saves whose active humans occupy different areas require reassignment
at session setup to a valid common area; never move them silently or overwrite
the source save. This is OPEN-014 until verified against content.

Acceptance: one through four humans, opposing directions, corners/doorways,
knockback, camera requests, death/revive, portals, modal UI, aspect-ratio changes,
disconnects and save/resume. Assert ownership uniqueness, collision validity and
visibility each tick; replay identical commands on x86_64/ARM64. For oversized
sprites or an impossible safe region, stop transition/layout activation instead
of violating the guard. AI-only reserve/off-map actors are not human cameras.

### 5.4 Mapping to the original

Shared-castle character allocation (survey §3) is the factual model to probe.
The local screen adds a spatial restriction and caps humans at four. Original
LAN/online entry, server character storage and higher human counts are recorded
as overridden, not implemented. Competitive multi-clan / Dark Warlord succession
must receive a concrete disposition under OPEN-013 before a parity claim; adding
local competitive modes or deleting them by assumption is not authorised here.

## 6. NG+ and three difficulties via the Aklimovich Overhaul v1.8 (D-012)

**Owner decision 2026-11-17 (D-012):** the **Aklimovich Overhaul & Balance Patch
v1.8** (community release, prerequisite Patch 1.3.2; survey S12) IS the difficulty
content of this port. Its three map/tier sets are the three difficulty tiers and
carry the NG+ flow. No further provenance hunt: do not substitute other mods and
do not relabel the base game. The survey's nonfunctional beta difficulty buttons
remain a parity question (F-37/OPEN-005), separate from this deliverable.

Planned integration is first-class native menu/session/save support, strictly
**without modifying any original game file** (owner requirement: "kein game files
ändern") — the base install stays byte-identical and no mod payload is bundled in
the repository:

1. Receive the lawfully held Aklimovich v1.8 package (owner-supplied or
   owner-approved source); record version, language, terms and the Patch 1.3.2
   prerequisite. Hash package and unpacked tree; independently review the manifest
   before trusting it. Never execute patch installers in the engine and never
   apply the mod by rewriting game files — data files it replaces (`Patch3.lot`
   et al.) are resolved at load time only.
2. Import to a separate user data directory. Verify every required file, reject
   mismatches and preserve the original install. Manifests contain paths, sizes,
   SHA-256, edition/dependency IDs and required/optional classification, never data.
3. Mount immutable base + compatible patch + Aklimovich v1.8 content overlay in an
   explicit documented order (VFS overlay: mod entries shadow base entries).
   Duplicate/conflicting entries fail unless the measured overlay rule allows
   them. No implicit alphabetic precedence.
4. Record content fingerprint, ruleset, difficulty and cycle in saves/replays.
   Never reuse a parity save silently as a modded save. NG+ creates a new save
   branch; validate carryover of hero/gear/spell state and reset of quests/world
   from the mod's documented rules. Keep the completed source save intact.
5. All three difficulties must be distinct, verified profiles of that content.
   Do not invent multipliers or rescale at load. Mid-cycle changes are disabled
   unless the mod rules explicitly support them.

| Condition | Required behavior |
|---|---|
| Base data valid, mod absent | Base parity mode fully usable; NG+/tiers unavailable with a clear missing-content explanation |
| One tier/prerequisite missing (e.g. 1.3.2 not present) | Do not advertise a complete three-difficulty set; block dependent starts |
| Mod corrupted, wrong version or untrusted | Reject that content layer; keep base mode and existing saves intact |
| Save references unavailable mod | Refuse that save with actionable details; never load under base rules |
| Aklimovich v1.8 + 1.3.2 present and hash-verified | Enable integrated NG+/difficulty flow and run content/progression acceptance matrix |

Graceful parity-only operation is a runtime requirement, **not completion of the
NG+ deliverable**. The NG+ deliverable is complete when the Aklimovich v1.8 tiers
run seamlessly end to end under D-012 with zero game-file modification.

### 6.1 Procedural Endgame Dungeons & D2-Style Replayability (D-013)

The opt-in Endgame / D2-Enhanced ruleset layers over verified owner content and
the D-012 Aklimovich v1.8 overlay. If the overlay is absent or fails hash
verification, L6 Endgame stays disabled and Base Parity Mode remains usable.
Each mode has separate ruleset and save fingerprints. Original game files stay
byte-identical.

Non-destructive runtime hooks at caves, portals, houses and shrines use §5.3
atomic group transitions to move the party together in four-player couch co-op.
Exit and town portals return the party through the same transition mechanism.

L1-08 (`OPEN-019`) determines the generator backend from the `World.lot` format.
A tile/block format enables synthetic isometric floors. Monolithic pre-rendered
maps use an Endless Realm multi-floor biome quad chain with procedural
`.rex`/`.lex` props, traps, chests and shrines, lighting variations, portal graphs
and boss waves. Dedicated `tod_rng` streams drive dungeon generation, affix rolls
and loot rolls. L6 must meet the §7 VIM1S memory, cache and frame-rate budgets.

1. Repeatable Endgame instance resets use a persisted 64-bit world seed.
   Instance resets preserve each clan's immutable `clan_id` and the partition's
   persisted `next_clan_id` counter.
   Base Parity saves remain untouched.
2. Saturating Depth progression starts at `1` and saturates at `UINT32_MAX` (`uint32_t`).
   Enemy stats, resistances, and drop rates use saturating fixed-point scaling
   clamped to documented safe ceilings. Terrorized regions rotate on a persisted
   deterministic simulation-tick/reset clock independent of wall time.
   Mid-run saves and replay checkpoints persist the full canonical simulation
   state per the `ARCHITECTURE.md` Save strategy for bit-identical save/reload
   and mid-run resume. This includes dungeon seed, floor, and layout,
   world/quest state, active entities/affixes/items, pending deterministic
   events, hero/inventory/Waystone/Uber-fragment/Mastery state,
   session/camera/viewport state, rotation index and tick/epoch, and the
   full `tod_rng_save` state (`4 × uint64_t` per stream).
3. Elite and Champion affixes.
4. Boss Portal Keys and Waystones.
5. Endgame-only Native Shared Clan Stash and partitioned single-file atomic
   profiles. Softcore Endgame and Hardcore Endgame each have their own
   container stamped with its ruleset and content fingerprint and bundling
   its Endgame clans, Shared Clan Stash, Collection Codex, and, in Hardcore,
   the Hardcore Fallen Ledger. The ledger has a fixed maximum entry capacity
   specified in `L6-01b` within the VIM1S §7 memory budgets.
   Base Parity Mode never opens, reads, or writes
   either container. Original game saves remain untouched.
   Each Endgame clan receives an immutable `uint64_t clan_id` allocated
   monotonically from the persisted per-partition `next_clan_id` counter.
   Allocation checks the counter against `UINT64_MAX` and refuses exhaustion
   before it can wrap to zero. Rollover carries the counter forward atomically.
   Clan IDs are never reused after deletion or death.
   `L6-01b` derives partition mode from the current persisted state. Let
   `R = remaining_steps` be the number of monotonic `(generation, revision)`
   steps before `(UINT64_MAX, UINT64_MAX)`. A post-rename directory-sync
   failure permits one full-rewrite retry per commit, for at most two steps
   total.
   - **Softcore.** Writable admission and ordinary saves require `R >= 2`
     before writing, leaving `R >= 1` after the initial rename. Only the
     single post-rename retry may reach `(UINT64_MAX, UINT64_MAX)`. An
     initial rename or retry that leaves `R < 2` immediately puts the
     partition in read-only mode, even while directory sync is pending.
     Only the in-flight commit may finish using its single retry. Refuse
     further ordinary saves and writable admissions in-session and across
     restarts.
   - **Hardcore.** Let `L = living_hardcore_clans`. The invariants are
     `R >= 2 * L` and `L + fallen_ledger_entries <= max_capacity`. Fail closed
     as corrupt if a loaded partition has `(L > 0 && R < 2 * L)` or
     `L + fallen_ledger_entries > max_capacity`. Each living clan reserves one Fallen Ledger slot and
     two steps for its live death commit and single post-rename retry.
     - **Normal writable (`R >= 2 + 2 * L`).** Admit writable sessions.
       Ordinary saves, including clan deletion, require `R >= 2 + 2 * L`
       before writing and preserve at least `2 * L` steps after any retry.
       Clan creation requires `L + fallen_ledger_entries < max_capacity`,
       `next_clan_id < UINT64_MAX`, and `R >= 2 + 2 * (L + 1)` before
       writing, leaving at least `2 * (L + 1)` steps after any retry.
     - **Closing / death-only (`L > 0` and `2 * L <= R < 2 + 2 * L`).**
       Refuse ordinary saves, clan creation, and normal writable admissions
       in-session and across restarts. Continue admitting locked death-only
       play sessions for surviving living Hardcore clans across restarts.
       A live death commit can consume its reserved ledger slot and two
       steps, reducing `L` to `L - 1` and preserving `R' >= 2 * (L - 1)`.
     - **Read-only (`L == 0` and `R < 2`).** Refuse all writable and
       death-only admissions.
     After either rename, if the resulting state has `R < 2 + 2 * L'`,
     enter death-only mode when `L' > 0` or read-only mode when `L' == 0`,
     even while directory sync is pending. Only the in-flight commit may
     finish using its single retry. The terminal pair is reachable only by
     the last living clan's single post-rename death-commit retry
     (`L == 1` to `L' == 0`) or by an ordinary Hardcore save's single
     post-rename terminal durability retry when `L == 0`.
   Live sessions serialize via an exclusive per-partition OS lock (`flock`) on a dedicated, never-replaced per-partition sidecar lockfile (never the renamed container inode),
   validate the strictly monotonic `(uint64_t generation, uint64_t revision)`
   pair, update atomically per the `ARCHITECTURE.md` Save strategy, and fail
   closed on corrupt primary containers. `L6-01b` specifies and fault-injection tests the concrete
   container layout, locked per-partition temporary-file cleanup, durable
   sync/retry/I/O-fault recovery protocol, and atomic rollover.
   `L6-01b` recovery retains the full pending save/death payload in memory
   across retries. A pre-rename failure leaves on-disk `(g, r)` unchanged,
   so the retry writes from `(g, r)` to the next step. Once `rename` commits
   `(g', r')`, immediately advance the session's expected pair to `(g', r')`
   so a retry after a directory-sync failure writes a fresh atomic container
   from `(g', r')` to the next step. If the single post-rename retry fails at any
   stage, including at `(UINT64_MAX, UINT64_MAX)`,
   fail closed immediately as an unrecoverable offline storage fault under
   D-004 without wrapping, deadlocking the UI, returning to menus/gameplay
   alive, or allowing further commits or writable admissions in the current
   process until Quit Application (after restart, admission is derived solely
   from the valid persisted on-disk container under D-004 with no hidden
   secondary state file; for a post-rename Hardcore death retry failure, the
   renamed container already records the dead clan in the Fallen Ledger), and for a live Hardcore
   death commit enter the terminal Unrecoverable Storage Fault dialog
   offering ONLY Quit Application (no Retry Commit, since the post-rename
   retry allowance is exhausted).
   Normal commits
   increment `revision`. Rollover increments `generation` and resets
   `revision = 1` while atomically carrying over all clans, stash, Codex, and
   Fallen Ledger intact. Both counters are checked against `UINT64_MAX` and never
   wrap. Revision checks compare the full pair, so reused revision numbers
   from an older generation can never pass.
6. Blacksmith and Shrine Cube transmutation recipes.
7. Loot highlighting and the Holy Grail Collection Codex. Each partition stores
   its own Codex atomically inside its container. The Codex records discovery
   metadata only and never feeds RNG or drop rolls.
8. Pinnacle Uber portals, optional saturating `uint32_t` post-cap Mastery,
   and opt-in Hardcore mode. See §6.1 item 5 (`L6-01b`) for step reservation
   and admission, including locked death-only play sessions across restarts
   when `L > 0` and `2 * L <= R < 2 + 2 * L`. If the single post-rename
   retry for a live Hardcore death commit fails at any stage, fail closed
   under D-004 and show the terminal **Unrecoverable Storage Fault** dialog
   offering ONLY **Quit Application**.
   For a live Hardcore death commit, `L6-01b` allows at most `3` automatic pre-rename write attempts. Pre-rename failures leave the on-disk `(generation, revision)` unchanged. If all attempts fail, retain the pending death in memory and enter a blocking **Storage Write Fault** dialog offering ONLY user-triggered **Retry Commit** (to retry the pre-rename write if storage recovers) or **Quit Application**, with no return to menus or gameplay alive under D-004. Live Hardcore death immediately invokes the
   synchronous `L6-01b` atomic container commit before returning to menus,
   committing the `clan_id` to its pre-reserved Hardcore Fallen Ledger slot
   together with clan state. Unrecoverable I/O errors fail closed without deadlocking the UI or
   reviving the dead clan. Reject any Hardcore clan whose immutable `clan_id`
   appears in the ledger. Preserving IDs across resets and allocating fresh
   IDs for deleted slots prevents ledger bypasses and collisions.
   An abrupt process crash (`SIGKILL`/fatal crash), power loss, permanent
   hardware/read-only filesystem failure prior to durable death commit,
   choosing Quit Application in the pre-rename Storage Write Fault dialog
   without a successful Retry Commit (exiting without modifying disk, with
   no hidden secondary shadow file), or manual external local file replacement
   can allow the last durable pre-death profile to be reloaded. This is an accepted offline
   single-player storage trust boundary under D-004 (no remote server or DRM).
   Replay playback is specified in `L6-01c`.

Every Endgame replay header, for both fresh runs starting with existing clan
gear and stash and mid-run resumed runs, embeds the complete initial clan,
hero, and gear snapshot, the partitioned Shared Clan Stash with checksum,
the Codex, and initial `tod_rng_save` stream states and Terrorized rotation
state. Hardcore headers embed only the active replay clan's initial
alive/fallen status (O(1) memory), with no multi-clan Fallen Ledger loaded
into replay memory. Mid-run resumed recordings additionally embed the full
canonical mid-run simulation checkpoint (dungeon seed/floor/layout,
world/quest state, entities/affixes/items, and pending events).
Every Endgame replay header, for both fresh runs and mid-run resumed runs,
embeds the ruleset ID and VFS content fingerprint, the initial run/world
configuration (`64-bit world seed`, difficulty tier, quest toggle, NG+ cycle,
Depth/Waystone parameters, logical viewport, and coop session setup), the
complete initial active clan, hero, gear, and Mastery snapshot, the partitioned
Shared Clan Stash with checksum, the Codex, and initial `tod_rng_save` stream
states and Terrorized rotation state. Hardcore headers also embed the active
replay clan's initial alive/fallen status. Mid-run resumed recordings additionally
embed the complete canonical mid-run simulation checkpoint. Replay playback runs strictly in memory using the embedded initial state,
the recorded command stream, and immutable hash-verified VFS content. Before playback, verify the replay
header's recorded ruleset ID and VFS content fingerprint against the
currently mounted immutable base and D-012/D-013 content layers. Fail closed
on mismatch per the `ARCHITECTURE.md` Replay header contract.
`L6-01c` enforces bounded header and section lengths, supported versions,
matching ruleset and content fingerprints, embedded snapshot checksums
(clan, Shared Stash, Codex, and checkpoint when present), checked size
arithmetic rejecting multiplication/addition overflow, and explicit
decoded-state quotas on all decoded counts and dimensions (map
width/height/tiles, floor/room counts, entities, affixes, items, stash/Codex
entries, and pending events) within VIM1S §7 memory budgets before allocating
buffers or entering simulation. Before allocating buffers or entering
simulation, use overflow-checked summation to enforce an aggregate replay
memory ceiling within VIM1S §7 memory budgets across all replay allocations
combined, including decoded initial snapshots, the mid-run checkpoint when
present, the decoded command stream, and playback buffers. Reject replays
whose individually valid sections together exceed the aggregate ceiling.
Before entering simulation, require semantic
validation of decoded snapshots and checkpoints, including in-bounds
coordinates against decoded map/floor geometry, valid walkable/room/floor
indices, valid non-dangling entity/item/affix/stash/Codex/event
cross-references, no duplicate active IDs, and valid RNG stream state.
Validate the recorded command stream structurally and semantically before
entering simulation, or validate each streamed chunk before dispatch while
enforcing stream-wide limits and ordering across chunks. Require bounded
total and per-tick command counts, monotonically non-decreasing tick order
across commands and chunks anchored at the header/checkpoint start tick,
valid player/seat indices matching the embedded coop session setup and
active roster, and valid command opcodes and payload bounds. Enforce an
explicit maximum replay tick span (`final_tick - start_tick`) and a total
simulated tick budget. Use overflow-checked integer arithmetic to validate
the declared header/end tick and every command tick delta relative to
`start_tick`. Require `start_tick <= command_tick <= final_tick` for every
recorded command. Fail closed on any command with `command_tick <
start_tick` or `command_tick > final_tick`, or any overflowing command tick,
before simulation or before dispatch for streamed chunks.
Verify these checks, including overflowed counts, out-of-quota dimensions,
dangling references, out-of-bounds coordinates, aggregate-budget exhaustion,
excessive or overflowing replay tick spans, commands after `final_tick`, and
malformed, out-of-order, or invalid-player command streams, with synthetic
malformed and oversized replay tests (OPEN-017 / B-014). Playback
performs zero reads or writes to live mutable profile containers, locks,
Shared Clan Stash, Codex, Fallen Ledger, or clan saves. Replay Hardcore death
updates in-memory state only.

## 7. VIM1S acceptance budgets

Reference hardware is described in manufacturer source S18 (survey §6). Working
Linux graphics driver/backend is **OWN-4 / OPEN-015**, not presumed from GPU name.
These initial numeric targets are adopted planning gates (D-006), unmeasured.
MiB means 2^20 bytes. Content files on disk are excluded from engine footprint;
resident mapped pages are not excluded from memory measurements.

| Metric | Acceptance threshold / scope |
|---|---|
| RSS / memory | ≤192 MiB steady gameplay; ≤384 MiB peak including load/video; total cgroup memory ≤512 MiB, swap disabled |
| GLES2 gameplay | ≥30 presented fps at 800×600 internal; frame-time p95 ≤33.3 ms, p99 ≤50 ms over ten-minute scenes |
| Software fallback | ≥30 fps at 640×480 internal, same content/rules; p95 ≤33.3 ms, p99 ≤50 ms; readable HUD and all four players |
| Sim + AI | At provisional 30 Hz, p95 ≤8 ms/tick and p99 ≤12 ms, no growing tick debt; revisit instrumentation if tick rate changes |
| CPU / thermal | Total engine ≤150% of one core averaged over gameplay; no thermal-throttling dependence for a passing result |
| Startup / area load | Cold launch to interactive menu ≤5 s; first playable area ≤8 s; later area transition ≤5 s on reference eMMC |
| Working caches | Initial total cache cap 96 MiB (sprites/maps/audio combined), within RSS limit; grow only with measured headroom |
| Engine artefacts | Stripped engine ≤12 MiB; installation excluding original content ≤100 MiB; SDL2 dynamic |
| Static menu idle | ≤2% of one core averaged over 60 s when no animated content/input; event-driven wait |
| Video/audio | Original media cadence without sustained underruns; peak memory as above; A/V drift ≤50 ms over a full movie |

The software path scales the same logical gameplay rectangle to its smaller
raster target. It must not change camera/leash rules or world visibility merely
because a different renderer was selected. Legibility is a separate gate; any
future logical viewport change is explicit, recorded and validated.

Protocol: release C11 build with compiler/options recorded; first run an ARM64
proxy under cgroup v2 memory.max=512 MiB, memory.swap.max=0 and cpu.max equivalent
to 1.5 cores. Record proxy CPU and calibration; quota is not an A35 emulator.
Measure synthetic worst cases at L0 and real scenarios from L2: dense battle,
spell effects, path congestion, inventory, four-human HUD, area transition and
movie. Report entity counts, seeds, content hashes, viewport/backend, OS/kernel,
SDL/driver, storage, clocks, temperature, cold/warm runs and distributions.

Run at least five cold loads and three ten-minute gameplay runs; a 30-minute soak
on real VIM1S at L4 checks heat/memory stability. Software and GLES2 both get
device gates. Perf-relevant changes require proxy before merge; real hardware
confirms milestone gates. A failure blocks the gate: optimise and remeasure, or
obtain an owner-approved D-entry before relaxing a budget. No “2D is cheap” waiver.

### 7.1 L0 baseline — measured on the live VIM1S (2026-11-17, L0-9)

Reference points for the L0 harness shells (code only, no assets). Harness:
`tools/vim1s-bench.c` (dependency-free static musl; fork/exec, wall =
fork→reap on CLOCK_MONOTONIC; peak RSS = max of two kernel mechanisms that
each cover the other's blind spot on this board kernel — post-exec
`/proc/<pid>/status` VmHWM sampled at 200 µs, exec-gated so the harness
image never pollutes the sample, and `wait4()` `ru_maxrss` of the reaped
child, which has no sampling gap but lags mid-run VmHWM slightly because the
child's `signal->maxrss` is not synced continuously; the max is a
conservative bound; `harness_rss_kib` in every record bounds the pre-exec
fork-copy inflation inherent in rusage). Binaries measured stripped
(`aarch64-linux-musl-strip`), deployed to `/root/todport/size` on the board;
all render gates rc=0 during the runs and the replay digests still match on
the stripped images. Board context: vim1s-console, kernel 7.0.0+ #3 SMP
PREEMPT (2026-11-09), 4× Cortex-A35, Mali-G31, 43.5 °C idle, warm page cache
(cold-launch protocol applies from L2 with real content). Medians of n runs,
ranges in parentheses; launch walls include 0.4–2 ms harness sampling
overhead (blocking-wait4 cross-check without the poll loop: 0.87 ms static /
3.67 ms GL, n=12 — the budget has three orders of magnitude headroom either
way). Measurement gotcha: `--ticks N` without observable output
dead-code-eliminates the whole tick loop (200M “ticks” still exit in
~1.5 ms) — time/RSS workloads must hold the shell alive with `--replay N`
(digest output forces real ticks; 50M digest ticks ≈ 18.7 s ≈ 374 ns/tick on
the A35 cluster — L0-sim floor, not a §7 sim metric; real per-tick cost is
measured with content from L2).

| Metric (L0 scope) | Baseline (median, range, n) | §7 acceptance | Headroom |
|---|---|---|---|
| Headless shell `todport` launch, static musl flavour | 1.26 ms (1.14–1.34, n=12; 2 outliers 4.83) | startup ≤5 s | ~4000× |
| Headless shell `todport` launch, GL flavour (dynamic musl) | 5.67 ms (5.29–5.73, n=12) | startup ≤5 s | ~880× |
| Peak RSS headless shell, 50M-tick replay, static | 408 KiB (404–412 KiB, n=6) | ≤192 MiB steady | ~480× |
| Peak RSS headless shell, GL flavour | 1.36 MiB (1.23–1.39 MiB, n=24) | ≤192 MiB steady | ~140× |
| Peak RSS GL gate `tests/test_render`, dummy driver | 8.01 MiB (7.99–8.08 MiB, n=12) | ≤192 MiB steady | ~24× |
| Peak RSS GL gate, kmsdrm + GLES2 on Mali-G31 | 26.3 MiB (26.3–26.3 MiB, n=5) | ≤192 MiB steady | ~7.3× |
| Peak RSS GL gate, wayland under vim1s-compositor | 30.3 MiB (30.2–30.3 MiB, n=5) | ≤384 MiB peak | ~12.7× |
| GL gate full-run wall, dummy / kmsdrm / wayland | 181.6 / 964.7 / 1277.4 ms | — (gate run, not gameplay startup) | — |
| Stripped size: `todport` static / `todport` GL / `test_render` GL | 1.57 / 1.74 / 1.72 MiB (raw 5.57 / 2.04 / 2.02) | stripped engine ≤12 MiB | ~6.9× |

Reading: the L0 shells sit two to three orders of magnitude inside the §7
memory, startup and artefact budgets. The real-driver render gates are the
reference points L2 gameplay must not lose sight of: kmsdrm 26.3 MiB and
wayland 30.3 MiB peak RSS (mapped GPU/compositor pages counted, per §7 rules)
already consume ~14–16 % of the steady budget before any content exists —
asset memory from L2 on has ~160 MiB headroom on the GLES2 path, and the
cgroup ceiling stays the binding constraint. Both L0 flavours link SDL2
statically by design (single-file board deploy); the §7 release criterion
“SDL2 dynamic” applies to the L2+ install layout and is recorded once that
layout exists. This table is the acceptance baseline from L1 on:
perf-relevant slices compare against it (protocol §7 above).

## 8. Roadmap L0–L6

Every row is expanded into ≤35-tool-call slices in [ROADMAP](../../ROADMAP.md).
Single writer per repo (AGENTS rule 8); workers execute bounded ≤35-call slices per ROADMAP.md, reserve calls for validation, and stop cleanly at slice/time boundaries.

| Milestone | Deliverable / gate | Blockers |
|---|---|---|
| L0 | **Complete (2026-11-17)**. Asset-free C11 build/platform/render/input harness, deterministic replay, synthetic leash and perf instrumentation; both backends render, `check-clean` passes. Live VIM1S baseline measured in §7.1. | `OWN-4` cleared for L0 |
| L1 | **In progress**. Edition/manifests, format specifications, owner-copy feature census, Aklimovich v1.8 manifest (D-012) and behavioral probe baselines. `OWN-1` and `OWN-2` manifests staged, LOT RE and readers active. | Remaining OWN-1 (representative owner saves and patch history notes for L1-10/OPEN-010); pending OWN-2 unpacked-tree hash verification and Patch 1.3.2 Wise payload diff (B-007); reference multiplayer OWN-3 |
| L2 | **Playable slice verified on host.** One original area, reference movement/combat/hero switching, HUD and saves. | OWN-1 and OWN-4 (L2-06 ARM64/VIM1S real-content budget gate) |
| L3 | All solo campaign systems/content, deep AI/tactics/combat probes, services/progression, full menus/controller/menu-touch, save continuity | OWN-1 and OWN-4; split into system-specific slices |
| L4 | Media, languages, render fidelity, robustness and both real VIM1S backend budgets | OWN-1/OWN-4; codec decisions |
| L5 | **Implemented and host-verified.** Four-player couch co-op with a shared-screen leash and the D-012 Aklimovich v1.8 runtime overlay with three NG+ difficulty tiers. | Content and edge-case audit, OWN-1, OWN-2, OWN-3, OWN-4, OPEN-013 disposition |
| L6 | **Implemented and host-verified.** D-013 opt-in procedural endgame dungeons (caves/portals/houses/shrines), D2-style replayability systems, and a partitioned profile container that isolates endgame progress from Base Parity. | L5, L1-08 (OPEN-019), D-013, OWN-1, OWN-4 |

Gate progression is evidence-driven: blocked content does not prevent independent
synthetic work, but cannot be marked passed. L3/L5 include every discovered child
inventory entry. Release requires all mandatory rows and additions passed, exact
scope exclusions recorded and no unresolved parity-critical OPEN items.

## 9. Risks and open questions

| ID | Uncertainty / risk | Closure evidence |
|---|---|---|
| OPEN-001 | Incorrect bootstrap developer/rights chain | S01–S06 correction; owner-confirmed edition and any remaining title-specific rights evidence; later binding-doc correction outside this pass |
| OPEN-002 | Exact edition, language, patch and content counts | OWN-1 manifest + complete UI/manual/install census |
| OPEN-003 | ~~Official mod identity, provenance, three difficulties and NG+ rules~~ **RESOLVED 2026-11-17 (D-012):** Aklimovich Overhaul v1.8 (prereq 1.3.2) is the difficulty/NG+ content; integration as runtime overlay, no game-file changes |
| OPEN-004 | Retail/beta human limits, modes, allocation and persistence | Versioned owner reference sessions, P-08 |
| OPEN-005 | Pause semantics, timing, patch behavior and rule fidelity | P-01/P-07 plus owner-copy readmes |
| OPEN-006 | LOT indexing, compression and overlays | Bounded reader spec and synthetic + private-copy validation |
| OPEN-007 | Live tick-rate freeze (`OPEN-018`) and P-03 combat hit envelopes remain for L2/L3 | L1-06 verified the [still-image format](../formats/s8.md) and `src/fmt/s8.{h,c}` on 4,029 files (190,077 frames) across base and D-012 tiers. L1-07 added [s8-anim.md](../formats/s8-anim.md) and `src/fmt/s8_anim.{h,c}`, covering 8-way and 16-way compass quantisation, the `(320,240)` world canvas pivot, Samurai `Armor0..2`/`Weapon0..3` lookup, external palette resolution, and `<Animations>` schema and event-frame metadata verified across 924 character definitions with zero direction-division mismatches. |
| OPEN-008 | XML.BIN field-level gameplay semantics per schema remain for L2/L3 slices | L1-05 narrowed OPEN-008. The binary wire format, bounded typed C11 reader (`src/fmt/xml_bin.{h,c}`), and 24-family schema inventory ([xml-bin.md](../formats/xml-bin.md)) were verified on 6,243 files across base and D-012 tiers. |
| OPEN-009 | Runtime trigger and quest execution remains for L2/L3 | L1-08/L1-09 completed the `World.lot` binary specifications and cross-area validation across all 55 levels. See [world.md](../formats/world.md) and the bounded C11 decoders in `src/fmt/world.{h,c}`. |
| OPEN-010 | Save import/export feasibility and state completeness | Paired-save analysis, version matrix and round-trip evidence; no guessed compatibility |
| OPEN-011 | Exact audio/video containers, codec versions and playback behavior | Own-copy media inventory and decoder/perf decision |
| OPEN-012 | Fonts, localisation, bindings and all UI states | Menu/language census, glyph and navigation matrix |
| OPEN-013 | Full source multiplayer features versus local-coop-only requirement | Owner-recorded disposition for competitive clans/succession and related capabilities; networking stays forbidden |
| OPEN-014 | Shared-screen constraints versus portals, reserves and separated saves | Content-specific placement/transition probes and four-player tests |
| OPEN-015 | VIM1S Linux image, GLES2 availability and actual budgets | OWN-4 real-device report for both paths |
| OPEN-016 | Hidden AI/combat state causes approximation drift | P-02–06 held-out scenarios, statistical envelopes, save/replay continuity |
| OPEN-017 | Corrupt data / unbounded decompression or pathfinding | Input quotas, fuzzed synthetic fixtures, operation budgets and peak-memory tests |
| OPEN-018 | Final simulation tick rate: the L0 harness runs a provisional 30 Hz fixed tick (implemented L0-2, `TOD_TICK_HZ_PROVISIONAL`); the original game's actual sim quantisation is unmeasured | P-01 timing probes on the owner copy must lock or correct the rate before content timing freezes; a change is a documented tick-clock/settings `tick.hz` constant, never variable-delta |
| OPEN-019 | ~~`World.lot` tiled/block vs monolithic pre-rendered map architecture determines the L6 procedural generator backend~~ **RESOLVED (L1-08):** Hybrid modular isometric `.S8` composition in `.lex` with `(FUR).rex` and `(qx,qy).rex` bundles. | Supports both L6 procedural assembly from furniture kits and Endless Realm quad chaining. |

| Blocker | Owner evidence / resource | Affected work |
|---|---|---|
| OWN-1 | Lawful exact game copy, manual/readmes, patch history and representative saves — **Partially fulfilled 2026-11-17:** GOG 1.2.18 EN installed tree + Manual.pdf staged in manifests/gog-1.2.18-en-installed.sha256 (183 files); patch history notes and representative saves still pending | All copy-dependent RE and parity validation; save/version parity (OPEN-010/L1-10) stays blocked until representative owner saves and patch history arrive |
| OWN-2 | **Staged 2026-11-17 (runtime gate pending)**. Patch 1.3.2 and Aklimovich v1.8 package hashes and all three tier `Patch3.lot` hashes staged in `manifests/mods-staging.sha256` | D-012 NG+/difficulty integration; **unpacked-tree hash verification per D-012 and the Patch 1.3.2 Wise payload diff (B-007) remain pending** |
| OWN-3 | Reference multiplayer environment/observations, including legally available additional installations if needed | P-08; no requirement to revive unavailable online services |
| OWN-4 | **Fulfilled for L0 2026-11-17** (live VIM1S §7.1 kmsdrm/wayland baseline) | L2–L6 real-content ARM64/VIM1S budget & device gates remain |

Largest risks: AI/sim effort, missing/unverified mod package files, unresolved multiplayer
scope, inaccessible original behaviors and device driver/performance limits.
Mitigation is early probes and explicit gates, not guessed mechanics or waived
features. Broader tagged work remains in [BACKLOG](../../BACKLOG.md).
