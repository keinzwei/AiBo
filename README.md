# AiBo - Artificial Intelligence Bot (6.0.0 FINAL | v9.3)

**Human-inspired Counter-Strike 1.6 Metamod bots with organic self-developing skill brains, distinct individual playstyles, Pro BHOP mechanics, and PureNav3D (`.TNAV`) navigation.**

**Creator & Maintainer: K9_einzwei** (GitHub: [keinzwei](https://github.com/keinzwei))

[![Version](https://img.shields.io/badge/version-6.0.0%20FINAL%20(v9.3)-blue)](https://github.com/keinzwei/AiBo/releases/tag/v6.0.0)
[![Platform](https://img.shields.io/badge/platform-Windows%20x86%20(Metamod)-0078D4)](https://github.com/keinzwei/AiBo/releases/tag/v6.0.0)
[![Navigation](https://img.shields.io/badge/nav-PureNav3D%20.TNAV%20v5-orange)](#purenav3d-tnav-v5-navigation)
[![Fair Play](https://img.shields.io/badge/perception-100%25%20Fair%20Human-brightgreen)](#fair-play-architecture)
[![License](https://img.shields.io/badge/license-GPL--2.0--or--later-green)](LICENSE)

[Download v6.0.0 (v9.3)](https://github.com/keinzwei/AiBo/releases/tag/v6.0.0) | [Bahasa Indonesia](README.id.md) | [Build Guide](docs/human-copycat/BUILD.md) | [Credits](CREDITS.md)

AiBo 6.0.0 FINAL (**v9.3**) is an independent Counter-Strike 1.6 Metamod bot engine built on YaPB and extended with the **Human Copycat**, **Apex Omniscience**, **Individuality Brain**, and **PureNav3D** subsystems. Every bot runs 100% locally inside the GoldSrc engine - no cloud AI, no GPU, no external API, and no wallhack or physics cheats.

> This repository publishes **AiBo 6.0.0 FINAL (v9.3)**, an independent community fork, not an official YaPB release.

## What's New in v9.3

- **Individual Character Profiles & Organic Self-Developing Brain (`copycat_individuality`)** - Eliminates uniform "clone-brain" bots. Each bot develops its own unbounded aim precision, per-weapon recoil mastery, BHOP rhythm, jiggle/wide-swing peek timing, and tactical personality across 8 archetypes, 7 BHOP styles, 5 spray styles, and 5 peek styles.
- **Persistent Disk Learning (`addons/AiBo/data/`)** - Both per-bot `BotCharacterBrain` files (`brains/<name>.brain`) and team-level `ApexOmniscienceBrain` state (`omniscience_v9.dat`: opponent tendencies, formation Q-values, and bot-discovered grenade lineups) automatically save across rounds and reload after server restarts.
- **Two Visibly Distinct Pro BHOP Styles (`copycat_bhop` & `copycat_aim`)**:
 - **`ParkourKnifeFlow`** - Pulls Knife mid-round across all primaries (AWP, AK-47, M4A1) with zero cooldown and zero accidental pistol picks, executes slope-safe mid-air apex duck-tucks, locks crosshair at 0-degree head-level, and snaps straight back to primary before combat corners (`PreCornerPrimaryDraw`).
 - **`PhoonCurveCarve`** - Gun-out aggressive entry hops featuring alternating +/-9.5-degree S-wave curve carving, boosted air-strafe lead, 1.30x wrist sweep, and wide corner-wraps.
- **PureNav3D `.TNAV` v5 Navigation (`nav_mesh` & `pure_nav_bridge`)** - 100% replaces legacy `.GRAPH` files with 3D flood-fill `.TNAV` generation (`max_cells = 24000`), flat crate/sill high-step probes (`normal.z >= 0.85`, `dz <= 62u`), preserved upward `NAV_JUMP`/`NAV_WINDOW` links (fixing inside-to-outside `de_dust2` B Window climbs), and `.TNAV`-grounded dynamic `SiteA` / `SiteB` / `Mid` team callouts.
- **Bidirectional RL & Live Formation Adaptation (`human_movement` & `copycat_omniscience`)** - Real reaction-time tracking, hit/miss HP-delta feedback, combat-death loss reinforcement, and live cross-round `reinforceFormationOutcome()` updates.
- **C4 Bomb Carrier Reliability (`human_autonomous`)** - Living Terrorists carrying C4 before plant never trigger `SaveWeapon` or loop in T-Spawn, backed by a 4.5s anti-loop alternate-bombsite switcher cleanly reset every round.
- **FastLadder Wiring & Extended Server Stay** - Diagonal `FastLadder` speed-climbing is active on ladders, and bots stay in matches longer without mid-round disconnects.

## Core Architecture & Features

| Subsystem | Key Capabilities |
| --- | --- |
| **Individuality Brain** (`src/copycat/copycat_individuality.*`) | 8 archetypes (`OneTapVirtuoso`, `SprayArtisan`, `FerrariEntry`, `AwpFlickMaster`, `SilentLurker`, `DisciplinedAnchor`, `KreedzProdigy`, `ClutchWildcard`), continuous unbounded skill evolution, and persistent `.brain` disk files. |
| **Apex Omniscience** (`src/copycat/copycat_omniscience.*`) | Shared tactical blackboard with realistic 0.35-0.65s comms delay, `.TNAV`-based `SiteA`/`SiteB`/`Mid` callouts, self-evolving CT/T formations, 7-map evolvable utility lineups + live lineup discovery on any map, and 3D pie-slicing pre-aim. |
| **Pro Movement & BHOP** (`src/copycat/copycat_bhop.*`, `copycat_pro_tech.*`, `src/human_movement.cpp`) | Single-authority first-person locomotion, 7 BHOP styles (including `PhoonCurveCarve` and `ParkourKnifeFlow`), jiggle peek, Ferrari wide-swing, crouch-peek, obstacle-aware air-strafing, and `FastLadder` climbs. |
| **Human Aim & Weapon Switching** (`src/copycat/copycat_aim.*`) | Human optical mouse kinematics, reaction delay, per-weapon learned recoil control, counter-strafe braking, scoped AWP rules, post-kill quick-switch, and unified knife-mobility switching for AWP/AK-47/M4A1. |
| **PureNav3D `.TNAV` v5** (`src/nav_mesh.cpp`, `src/pure_nav_bridge.cpp`) | Automatic 3D flood-fill navmesh generation with zero legacy `.GRAPH` files, funnel string-pulling, crate/window jump preservation, and SIMA-2 area risk decay. |

## Fair Play Architecture

AiBo is engineered around **100% fair human-perception rules**:
- **Zero wallhack** - Bots only react to enemies confirmed via live line-of-sight traces or teammate callouts delayed by 0.35-0.65s.
- **Zero physics cheats** - Movement, BHOP, air-strafing, and ladder climbs operate purely through standard GoldSrc client inputs (`forward`, `side`, `angles`, `IN_JUMP`, `IN_DUCK`).
- **Strict AWP discipline** - Preserves realistic scoping, shot pacing, and close-range sidearm transitions.

## Installation (Windows / Metamod)

1. Download the release package from **[Releases v6.0.0](https://github.com/keinzwei/AiBo/releases/tag/v6.0.0)**.
2. Close Counter-Strike 1.6 / HLDS completely.
3. Copy `AiBo.dll` into:
   ```text
   cstrike/addons/AiBo/bin/AiBo.dll
   ```
4. Register AiBo in `cstrike/addons/metamod/plugins.ini`:
   ```text
   win32 addons/AiBo/bin/AiBo.dll
   ```
5. *(Recommended when upgrading from older `.TNAV` versions)* Delete old `cstrike/addons/AiBo/nav/*.tnav` files so **`.TNAV` v5** regenerates cleanly on map load.
6. Launch a map and verify in the game console:
   ```text
   aibo version
   aibo_human_status
   aibo_human_aim_status
   aibo_learning_status
   aibo_final_status
   ```

### Persistent Data Directories

AiBo automatically creates and maintains these folders under `cstrike/addons/AiBo/`:

| Path | Contents |
| --- | --- |
| `nav/<map>.tnav` | PureNav3D v5 3D navmesh (auto-generated on first load) |
| `data/brains/<bot>.brain` | Per-bot self-developed aim, spray, BHOP, peek, and tactical brain |
| `data/omniscience_v9.dat` | Learned opponent tendencies, formation Q-values, and discovered grenade lineups |

## Key Console Settings

Edit `cstrike/addons/AiBo/conf/AiBo.cfg` for persistent server configuration:

| CVar | Default | Description |
| --- | ---: | --- |
| `aibo_human_aim_level` | `100` | Global Pro aim ceiling (`-1` enables adaptive mode). |
| `aibo_human_aim_skill` | `100` | Base aim skill factor. |
| `aibo_human_reaction_skill` | `100` | Base human reaction time skill factor. |
| `aibo_human_pro_profiles` | `1` | Enables individual pro weapon roles and archetypes. |
| `aibo_human_hltv_skill` | `1` | Enables profile ability weighting. |
| `aibo_human_ct_patrol` | `1` | Enables dynamic CT site & map-control patrols. |

## Building from Source (Win32 Cross-Compile)

AiBo 6.0.0 FINAL compiles cleanly on Linux for Windows x86 (`i386`) using MinGW-w64, CMake, and Ninja:

```bash
cmake -S . -B build-win32 -G Ninja \
  -DCMAKE_TOOLCHAIN_FILE=cmake/toolchains/windows-x86-mingw.cmake \
  -DCMAKE_BUILD_TYPE=Release \
  -DAIBO_WITH_AMXX=OFF
cmake --build build-win32 -j$(nproc)
python3 tools/check_dll.py build-win32/AiBo.dll
```

Run the v9.3 unit & regression test suite natively with `g++`:

```bash
g++ -std=c++17 -O2 -fno-exceptions -Isrc -Iinc \
  tests/triple_audit_v93_test.cpp \
  src/copycat/copycat_core.cpp src/copycat/copycat_lite.cpp \
  src/copycat/copycat_individuality.cpp src/copycat/copycat_omniscience.cpp \
  src/copycat/copycat_aim.cpp src/copycat/copycat_bhop.cpp \
  -o triple_audit_v93_test && ./triple_audit_v93_test
```

## License & Credits

Licensed under **GPL-2.0-or-later** (see [LICENSE](LICENSE) and [COPYING.GPL-2.0](COPYING.GPL-2.0)). Built on the YaPB foundation; see [CREDITS.md](CREDITS.md) and [NOTICE-AiBo.md](NOTICE-AiBo.md) for full attribution.
