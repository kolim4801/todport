# Community RE survey — Throne of Darkness

Survey: **2026-11-17**, bootstrap / FMT-0. Facts, source provenance and licences
only, in our own words, under [LEGAL §4](../../LEGAL.md). No game files, source
code, decompiler output, screenshots or tool implementations were imported.
Web evidence is not a substitute for the owner's exact edition. OPEN identifiers
are registered in [MASTER-PLAN §9](../plan/MASTER-PLAN.md#9-risks-and-open-questions).

## 1. Identity, rights and legal availability

**Identity correction:** the live [GOG product page][S01] names **CLICK
Entertainment** as developer and **Activision** as publisher. Its legal notice
attributes copyright and the Throne of Darkness mark to **Activision Publishing,
Inc.** This is the strongest current commercial attribution located. GOG sells a
Windows edition and lists a manual. The exact edition owned here remains OWN-1;
a storefront listing does not establish which installer the owner possesses.

The [ESRB record][S02] identifies Sierra Entertainment. A surviving reproduction
of Sierra's September 25, 2001 shipping announcement names CLICK as developer and
Sierra as publisher [S03]. A contemporary report records Sierra acquiring the
publishing rights [S04]. The manual's historical credits refer to CLICK and
Vivendi Universal Interactive Publishing [S05]. These sources **do not support
the Zono / Asmik Ace / Titus chain stated in the bootstrap premise**. No
title-specific evidence for that chain was found. Project guidance and LEGAL.md were not
edited in this seven-document pass; the attribution discrepancy is OPEN-001.

Microsoft reports completing its Activision Blizzard acquisition on October 13,
2023 [S06]. Corporate ownership alone does not establish every title-specific,
regional or middleware right. Thus: current publicly asserted game rights holder
and digital publisher = Activision Publishing; complete chain of title and any
retained third-party rights = **OPEN-001**, not a claimed legal determination.

**Availability:** GOG is a verified legal digital storefront [S01]. Searches for
the exact title on Steam did not locate a matching 2001 product page. The Steam
result *ESDRAZ: THE THRONE OF DARKNESS* is a different game [S07]. This is a bounded
negative finding, not proof that no other authorised storefront exists. No
abandonware/repack site is treated as a lawful source or ownership evidence.

**OWN-1 evidence needed:** the owner must make available, privately, their legally
obtained installer or complete installed tree, edition/language/version, manual,
readme and any patch history; representative saves are needed later. Record hashes
of the installer and installed files without account details or purchase receipts
in the repository. If digital availability changes, use the owner's original
media and manuals with provenance instead; do not substitute an unlicensed
download. No copy has been inspected during this survey.

## 2. Release, patch and mod evidence

The following separates released updates, historically announced features,
community uploads and **unverified official mods**.

| Name / version | Evidence and content | Confidence / acquisition limits |
|---|---|---|
| Retail, 2001 | Sierra shipping announcement [S03] | Public historical record; match to OWN-1 |
| Patches 1.1.10 and 1.2.18 | Readme transcription [S08]; PCGamingWiki lists 1.2.18 and language-specific packages, with a separate Polish version [S09] | Historical patch evidence; verify original readmes, bytes and language applicability under OWN-1 |
| Patch 3 Beta, 1.3.2 | Transcribed readme describes multiplayer Quests and Coop options, map scrolling, inventory shortcuts, and raising the selectable player maximum to 35 [S08] | Not evidence of a completed final release or of three working difficulties |
| Announced Patch 3 changes | November 2001 reporting attributes planned new multiplayer options and difficulty changes to CLICK [S10] | Announcement, not proof of delivery |
| “Throne of Darkness Unofficial Patch v.1.3.2 beta” | Gamepressure categorises a download under this name [S11] | Conflicting official/unofficial labelling; uploader provenance and original distribution terms unresolved |
| Aklimovich's Overhaul and Balance Patch, v1.8 | Author page describes broad balance changes and three map sets: initial, medium, hard; depends on 1.3.2 and replaces `Patch3.lot` [S12] | **Fan mod**, credited to Aklimovich, not an official difficulty expansion |
| Official mods providing NG+ / three difficulties | None authenticated by this survey | **OWN-2 / OPEN-003**: names, original publisher release, contents, licence and acquisition source required |

The 1.3.2 readme transcription explicitly reports nonfunctional difficulty
selection and advises Easy [S08]. This contradicts treating the beta as a proven
three-difficulty implementation. The fan overhaul also warns of difficulty-button
and save compatibility problems [S12]. Its listing is evidence of an existing
community project, not authority to replace the owner's official-mod requirement.

No authenticated, currently authorised official-mod download and no express
redistribution grant for the requested NG+ content were established. GOG's base
game listing does not establish inclusion of these mods. Community mirrors are
discovery leads, **not verified legal acquisition routes**. Obtain the owner's
lawfully held packages and their original terms, or an authenticated rights-holder
release (OWN-2). A checksum verifies identity against a trusted manifest; it does
not establish authorship, ownership or permission.

Repository stance comes from LEGAL §2: never commit or redistribute original mod
files. “Bundled as first-class content” means native integration and verified
runtime loading of separately supplied files. Exact mod names remain unknown;
inventing “official Easy/Medium/Hard mods” would misrepresent the survey.

## 3. Gameplay and original multiplayer

Sierra's release announcement describes seven samurai with up to four deployed
and an AI play-calling interface, and advertises **eight human players** [S03].
GOG describes a tactical party action RPG [S01]. Contemporary review evidence
describes real-time combat and prerendered character graphics [S13]. A tactical
pause that accepts queued orders was **not verified**; the searchable manual had
no “pause” match. “Real-time-with-pause” is an OWN-1 behavioral question
(OPEN-005), not an established feature or authority to add one.

The seven class names are Leader, Archer, Brick, Ninja, Wizard, Swordsman and
Berserker [S13]. Wikipedia identifies the four clans as Mori, Oda, Tokugawa and
Toyotomi [S14]. Exact starting statistics, clan differences, campaign paths and
content totals still require OWN-1; these names are not an extracted catalogue.

The manual describes LAN and Sierra online play, with local versus server-stored
characters; shared castles permit character selection by multiple participants.
Its campaign pits clans against the Dark Warlord, with the victor taking over the
opposing role. It states an eight-person maximum [S05, multiplayer pp. 50–54].
The patch transcription's later 35-player limit [S08] must be kept separate from
the retail limit. Wikipedia's unqualified 35-player/three-mode summary [S14] is
insufficient to define the installed version's mode matrix. Exact terminology,
hero allocation, simultaneous deployment and join/leave behavior remain
**OPEN-004 / OWN-1**.

Observed/publicly described categories are therefore: solo campaign; LAN and
online entry routes; competitive Dark Warlord succession; shared-clan play; and
beta Quests/Coop options. These are not necessarily five separate menu modes.
Coop in the beta disables player killing, and Quests requires Coop [S08]. No
four-person shared-screen couch implementation was identified in these sources.

Scope consequence is recorded in D-004: this port's local-only requirement
excludes the original network services and human counts above four. Mapping
competitive multi-clan play to one constrained cooperative screen is unresolved
(OPEN-013); do not silently erase those source features or advertise literal
multiplayer parity. The owner-approved continuous one-hero-per-human model is
closest to the documented shared-castle allocation, not merely passing the solo
leader cursor around.

## 4. Community format knowledge

[CTPAX-X's own catalogue][S15] lists *Throne of Darkness tools v1.4*, dated
2014-08-07: LOT unpacking/packing, S8-to-TGA conversion, and conversion between
Unicode XML.BIN and XML. It advertises C sources. **Only its descriptive catalogue
was read; no source/archive was opened or downloaded.** Its licence notice excludes
third-party material and borrowed assembly from its general Apache-2.0 statement.
That warning makes wholesale reuse unsuitable for this clean-room workflow.

| Area | Public evidence | Unresolved facts / next blocker |
|---|---|---|
| Archives | `.LOT` tool pairing [S15]; fan mod uses `LotFiles/Patch3.lot` [S12] | Header, index, compression, checksums, case handling, duplicate/patch order: OPEN-006, OWN-1 |
| Sprites / images | `.S8` image collections converted to TGA [S15] | Pixel encoding, alpha/palette, pivots, directions, frames and timing; TGA is tool output, not proof of native assets: OPEN-007 |
| Structured data | Unicode `.XML.BIN` conversion advertised [S15] | Token encoding, schema and actual coverage of gameplay/UI/levels: OPEN-008 |
| Maps / levels | Mod author reports alternative map sets inside a patch archive [S12] | No standalone primary binary specification found for tiles, collision, navigation, entities or triggers: OPEN-009 |
| Saves | Community knowledge identifies an install-relative `Saved` directory [S12] | No verified save extension/layout, checksums, clan/character/world partition or import contract: OPEN-010 |
| Audio | Manual credits Miles Sound System and MPEG Layer-3 playback [S05] | Does not prove that every sample is MP3; containers, music/voice/effects formats and spatial metadata: OPEN-011 |
| Video | Manual credits Bink Video [S05] | Exact file suffixes, Bink revision, dimensions, track layout and subtitle behavior: OPEN-011 |
| UI / fonts | No primary specification located | Font bitmap/metrics, string encoding, localisation and UI layout bindings: OPEN-012 |
| Configuration | Patch transcription names `Config/Throne.cfg` and key binding changes [S08] | Complete defaults, grammar and per-version differences: OPEN-012 |

No `.PAK` format is assumed: the title-specific evidence is LOT. No engine
relationship to sibling ports, compression algorithm, map extension, save
structure or sprite-animation layout is inferred from the release year. The
manual's middleware acknowledgements do not grant a licence to port those
libraries. Own-copy identification precedes decoder selection.

## 5. Ecosystem and prior-art search

| Site / project | Finding | Limits |
|---|---|---|
| GOG title forum [S08] | Patch discussion and historical readme transcription | User posts are not publisher authentication |
| Nexus Mods [S12] | Named fan balance overhaul and dependencies | Author permissions and supplied-file provenance require separate checks |
| CTPAX-X [S15] | Existing archive/image/binary-XML tools | Format-tool prior art exists; not a complete native engine |
| PCGamingWiki [S09] | Version, installation and compatibility catalogue | Secondary source; verify edition details against OWN-1 |
| Neoseeker forum / guide [S16] | Title community and UnSub strategy guide | Guide page fetch returned 403; no claimed complete inspection |
| dxwrapper compatibility wiki [S17] | Lists Throne of Darkness in its DirectDraw conversion support table | Windows compatibility wrapper, not a clean-room game engine |

Exact-title searches combined with `source port`, `open source`, `decompilation`,
`engine`, `site:github.com`, `file format`, `official mods`, `NG+` and `difficulty`
found **no identifiable complete native port, game-engine source release or full
decompilation project**. This is limited to publicly indexed results checked on
the survey date. It is not proof of nonexistence, absence of contamination risk,
or absence of all community format knowledge: S15 is a positive counterexample
to the last claim. Search-result previews were not used as binary specifications.

## 6. Source and licence register

All links checked or searched on 2026-11-17. No verbatim passages were imported.
Authored documentation mirrored on another host remains copyrighted source
material; a mirror does not confer redistribution permission. “No grant found”
describes this survey, not a claim about all possible licences.

| ID | Source / provenance | Licence treatment / access |
|---|---|---|
| S01 | [GOG product][S01], live storefront and legal notice | Proprietary commercial page; facts and URL only |
| S02 | [ESRB title record][S02], rating authority | No open reuse grant established |
| S03 | [Sierra shipping release reproduced at GameSurge][S03] | Publisher-authored release on third-party archive; no text copied |
| S04 | [GameSpot: Sierra acquires publishing rights][S04] | Copyrighted reporting; historical evidence |
| S05 | [Manual, searchable reproduction][S05], pp. 2, 14–29, 50–54, 65–66 | Original publisher-authored manual; host/uploader permission not verified; compare owner's manual before freezing rules |
| S06 | [Microsoft acquisition announcement][S06] | Primary corporate announcement; not a title-specific IP assignment |
| S07 | [ESDRAZ Steam page][S07] | Primary listing for a different title |
| S08 | [GOG patch readme discussion][S08] | Community transcription of historical readmes; provenance provisional |
| S09 | [PCGamingWiki][S09] | CC BY-NC-SA 3.0 reported by its [encyclopedia entry](https://en.wikipedia.org/wiki/PCGamingWiki); [copyright page](https://www.pcgamingwiki.com/wiki/PCGamingWiki%3ACopyrights) direct fetch blocked; facts/links only, no text relicensed as CC BY |
| S10 | [4Gamer patch announcement report][S10] | Copyrighted reporting; plans only |
| S11 | [Gamepressure file catalogue][S11] | Mirror metadata; original package permission unverified |
| S12 | [Aklimovich's author description][S12] | No open redistribution grant established; fan authorship explicit |
| S15 | [CTPAX-X descriptive catalogue][S15] | Apache-2.0 statement with explicit third-party/borrowed-assembly exclusions; no implementation consulted |
| S13, S14 | [GameSpot review][S13], [Wikipedia][S14] | Copyrighted review (search extract; direct fetch failed); Wikipedia CC BY-SA; discovery/corroboration only |
| S16 | [Neoseeker forum][S16], [guide][S16G] | Copyrighted community material; guide direct fetch blocked |
| S17 | [dxwrapper project wiki][S17] | Project-authored compatibility list; code licence not evaluated, no code consulted |
| S18 | [Khadas VIM1S specifications][S18] | Manufacturer specification; hardware facts only |
| S19 | [SDL2 renderer hint documentation][S19] | Official API documentation; footer specifies CC BY 4.0; API facts only |

S18 specifies S905Y4, four Cortex-A35 cores at up to 2 GHz, Mali-G31 MP2 and
2 GiB-class RAM (manufacturer labels it 2 GB). This is hardware capability, not
evidence that the target Linux image supplies a working GLES2 driver. S19 lists
`opengles2` and `software` render drivers; runtime availability must be probed.

[S01]: https://www.gog.com/en/game/throne_of_darkness
[S02]: https://www.esrb.org/ratings/6242/throne-of-darkness/
[S03]: https://gamesurge.com/archive/september2001.shtml
[S04]: https://www.gamespot.com/articles/sierra-grabs-throne-of-darkness/1100-2447201/
[S05]: https://www.scribd.com/document/846550915/Throne-of-Darkness-Manual
[S06]: https://blogs.microsoft.com/blog/2023/10/13/welcoming-the-legendary-teams-at-activision-blizzard-king-to-team-xbox/
[S07]: https://store.steampowered.com/app/2175670/
[S08]: https://www.gog.com/forum/throne_of_darkness/patch_info_v1110_v1218_v132_beta_1/page1
[S09]: https://www.pcgamingwiki.com/wiki/Throne_of_Darkness
[S10]: https://www.4gamer.net/games/001/G000101/20011117070343/
[S11]: https://www.gamepressure.com/games/throne-of-darkness/mods-trainers/z61a22
[S12]: https://www.nexusmods.com/throneofdarkness/mods/5?tab=description
[S13]: https://www.gamespot.com/reviews/throne-of-darkness-review/1900-2816390/
[S14]: https://en.wikipedia.org/wiki/Throne_of_Darkness
[S15]: https://www.ctpax-x.org/index.php?goto=files&lang=en&softpage=5
[S16]: https://forums.neoseeker.com/2428/
[S16G]: https://www.neoseeker.com/thronedarkness/faqs/62598-throne-of-darkness-a.html
[S17]: https://github.com/elishacloud/dxwrapper/wiki/DirectDraw-to-Direct3D9-Conversion/aad356e149fa8ea2c91e8248129ab94ca590b547
[S18]: https://dl.khadas.com/products/vim1s/specs/vim1s-specs.pdf
[S19]: https://wiki.libsdl.org/SDL2/SDL_HINT_RENDER_DRIVER
