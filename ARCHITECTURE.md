# Architecture — proposed native engine

Planning baseline, 2026-11-17. No engine code is introduced by this pass.
[MASTER-PLAN](docs/plan/MASTER-PLAN.md) governs scope, budgets and unresolved
questions; [DECISIONS](DECISIONS.md) records policy. Original format names below
are survey leads, not already implemented readers.

## Module contracts

| Module | Owns | May consume | Must not do |
|---|---|---|---|
| `core` | IDs, bounded memory, deterministic math/RNG, canonical encoding, tick scheduling | Standard C11 | Depend on SDL, asset bytes or device clocks inside sim primitives |
| `platform` | SDL2/window/audio devices, filesystem and monotonic clock adapters | core, OS, SDL2 | Mutate gameplay state |
| `vfs` | Verified base/patch/content mounts and read handles | core, platform filesystem | Modify source install or execute imported files |
| `fmt` | Validated decoding to engine-owned structures | core, VFS byte views | Expose pointers into unchecked data as sim objects |
| `sim` | World, actors, combat, items, quests, session ownership, saves | core, validated content | Depend on rendering, device events, file completion order or wall clock |
| `ai` | Tactic evaluation, perception and navigation jobs | core, explicit sim query interfaces | Write arbitrary sim internals; issue unbounded work |
| `input` | Device bindings, player slots and command construction | core, platform events, UI context | Change damage, probabilities or other rules |
| `ui` | Focus, original screens, local-player HUDs and transactional requests | input, read-only snapshots | Bypass sim validation to alter inventory/quests |
| `render` | Draw-list consumption, presentation/caches and media frame display | snapshots, decoded resources, SDL2 | Feed interpolated positions back into sim |
| `audio` | Stream/mix queues and event playback | read-only event stream, decoded resources, SDL2 | Advance game timers or RNG |

Application orchestration lives at the platform/core boundary; sim and AI exchange
queries/intents through explicit interfaces to avoid circular hidden ownership.
There is no network module, server process, sockets, account flow or downloader.
Future import/inspection helpers are C11 tools, with their scope separately
authorised after this docs-only pass. Build tooling: CMake + Ninja, clang/gcc.

## Data flow and trust boundaries

```mermaid
flowchart LR
  O[Owner files outside repository] --> V[Verify provenance and hashes]
  V --> F[Immutable VFS mounts]
  F --> D[Checked format readers]
  D --> C[Validated content tables]
  I[SDL device events] --> U[UI and per-player input]
  U --> Q[Tick-stamped command queue]
  C --> S[Authoritative fixed-tick sim and AI]
  Q --> S
  S --> P[Read-only presentation snapshot]
  P --> R[Ordered draw list]
  R --> G[SDL2 GLES2]
  R --> W[SDL2 software]
  S --> A[Audio event queue]
  S --> K[Canonical save and replay state]
```

Future user storage separates imported gamedata, immutable official overlays,
native saves, settings and disposable caches. Use XDG directories through platform
helpers; absolute locations are configuration, never compiled-in assumptions.
Hash manifests identify edition/language/version and required/optional files.
Reject traversal, symlink escapes, arithmetic overflow, unexpected duplicates and
unbounded expansion. Do not mount unverified overrides implicitly. Revalidate
content on import and detect changes before resuming a fingerprinted session.

Decode jobs return immutable results. Sim-visible availability changes only at
explicit deterministic barriers; variable disk/worker timing cannot change a
spawn, hit or AI decision. The render side may delay a frame but cannot suppress
a gameplay event because its sprite was not loaded. Cache eviction never deletes
authoritative world state.

## Render and media paths

One ordered 2D list carries tile/sprite/UI primitives with stable layers, pivots,
clipping, blend mode, palette/material and resource handles. Preserve source
draw order and hit selection independently of batching. Transparent overlap is
not reordered merely to save draw calls. OWN-1 establishes the actual projection,
animation, colour and occlusion behavior (OPEN-007/009).

Request SDL2 `opengles2` on ARM; inspect/report the resulting renderer. Fall back
to SDL2 `software` through the same list; both names are documented by
[SDL2](https://wiki.libsdl.org/SDL2/SDL_HINT_RENDER_DRIVER). No GLES3-only effects.
The planned logical canvas and separate performance-test resolutions are in
MASTER-PLAN §7. Output scaling/letterboxing leaves logical selection and leash
coordinates consistent. The smaller software raster target must pass readability and
camera tests before acceptance; it cannot silently remove UI or content.

Bound texture/decoded-image residency, upload queues, map streaming and media
buffers. Audio receives timestamped events with stable IDs; render/audio clocks
can interpolate presentation without changing sim. Bink/Miles/MP3 are
[survey leads](docs/formats/research-notes.md#4-community-format-knowledge), not
approved dependencies. Decoder and installer dependencies need measured size and
licence entries. No original DLLs or static LGPL library code enter releases.

## Determinism contract

The initial asset-free harness uses 30 ticks/second. P-01 must determine whether
that is sufficient for original timing before locking the content profile. Time
is integral ticks plus explicit sub-tick units where measured rules require them.
No variable-delta integration, unseeded RNG, undefined signed overflow, platform
`rand()`, native struct dumps or floating-point sim arithmetic.

At each tick, process session changes, sorted human commands, AI intents,
movement/camera constraints, combat/status events and quest/progression changes
in a documented stable order. This is a proposed ordering: original simultaneous
event precedence must be measured before combat rules freeze. Sort by tick,
player slot, sequence and stable entity ID as appropriate; define tie rules.

Choose a documented fixed-width PRNG specification in L0, with test vectors and
separate streams for simulation subsystems. Save every stream state. Cosmetic
variation uses a separate non-authoritative stream. Navigation uses bounded
operation counts and stable queue ordering; serialize unfinished jobs if they
affect later decisions. Threads never race to commit gameplay results.

Replay header: engine/ruleset schema, content fingerprint, seed/state, logical
viewport and initial state hash. Log canonical commands and session events;
compute hashes of canonical authoritative state per tick. Compare x86_64/ARM64,
gcc/clang, both renderers, different frame rates and save/resume boundaries. A
matching hash proves this implementation's reproducibility, not original parity.
Private reference probes supply that separate evidence.

## Save strategy

Native saves use a new documented versioned format: explicit byte order, bounded
lengths, typed sections, checksum and migration version. Store world/quest state,
entities and IDs, progression, items, RNG, pending deterministic events/AI work,
session ownership, camera state, logical viewport, difficulty and NG+ cycle.
Device handles and pointers are never persistent; reconnect devices to saved
player slots through session setup.

Write to a temporary file in the save directory, validate, sync and atomically
replace the destination, retaining recoverable previous state. No `/tmp` use.
Reject unsupported versions, corrupt lengths and content/ruleset mismatches
before touching current play state. Interrupted save/load must preserve the old
valid save. A checksum is corruption detection, not proof of trust.

Original-save compatibility is a dedicated OPEN-010 workstream: establish
character/clan/world partitions, progression and all hidden state from privately
supplied paired saves. Plan a read-only importer into a new native slot, preserving
source files. Bidirectional export is unresolved until representability and
round-trip evidence exist; never promise binary compatibility or drop unknown
fields silently. Port-only coop/NG+ state may not fit original formats. Every
unrepresentable field receives an explicit compatibility disposition before
claiming save parity.

## Coop state and constraints

Authoritative session state includes player slots 0–3, hero ownership map, original
party commander, separate camera owner, viewport profile, camera position,
pending hand-off, group-transition readiness and pause/resume state. One hero has
at most one human owner. Device disconnection pauses coordination and preserves
ownership until the session explicitly reassigns it; no input from a reconnected
pad can claim another slot automatically.

Unowned deployed heroes use measured AI policy. Human owners remain in continuous
control regardless of leader/camera selection. Cross-player inventory actions
and shared service costs pass through validated atomic commands. Stable ordering
resolves simultaneous loot claims without duplication; any departure from
measured original allocation is recorded as a coop policy.

The canonical leash/camera equations and edge behavior live in MASTER-PLAN §5.
Bounds are logical, collision-aware and applied before committing movement and
camera state. Camera movement cannot push a stationary non-owner off screen.
Resize changes presentation only until an explicit paused viewport transition
passes feasibility checks. Shared modal views preserve the gameplay rectangle
or pause before changing it. Hand-off, knockback, revival and portals all retain
the visibility invariant.

Travel to another area is an atomic group operation. A geographically split
party from an original save cannot enter an active couch session until the user
chooses a valid common-area configuration; original saves remain intact. No
split-screen, arbitrary teleport rescue, networking or unlimited zoom substitute.

## Content profiles and acceptance

Base parity, patch-specific behavior and authenticated official-mod profiles
are explicit immutable rule/content identities, not a pile of global toggles.
No unauthenticated official-mod profile is currently defined. NG+ carryover/reset
tables await OWN-2. Missing mods leave base mode available and reject dependent
saves without conversion. Three difficulty labels must correspond to verified
rules, never fabricated multipliers.

Architectural gates: checked input boundaries, cross-architecture replay,
save/resume continuity, all-player visibility, complete input navigation, bounded
memory and both real-device render paths. See ROADMAP for implementation slices.
