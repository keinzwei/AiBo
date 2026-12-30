# AiBo 6.0.3 Hybrid — PureNav3D-DoorVision + SIMA2 + BHOP (Zero `.GRAPH`)

Hybrid build combining **AiBo 6.0.3**'s proven GoldSrc engine (buying, C4 plant/defuse, hostages, combat, aim, chat, radio, menus, copycat) with **AiBo 7.0.3**'s navigation and movement stack, replacing **100%** of the legacy `.GRAPH` waypoint system.

## What Was Ported from AiBo 7.0.3 -> AiBo 6.0.3

1. **PureNav3D (`inc/nav_mesh.h`, `src/nav_mesh.cpp`, `inc/pure_nav_bridge.h`, `src/pure_nav_bridge.cpp`) — 100% `.GRAPH` Replacement**
   - `Graph::LoadGraphData()` (`src/graph.cpp`) now loads `addons/aibo/nav/<map>.tnav` or Valve CS:CZ/Source `.nav` (v1–v16), or auto-generates a 3D Flood-Fill NavMesh (62u ledge/B-Window climbable, 3D hull-clear portals) directly from map entities and saves `.tnav`.
   - Projects `NavArea` geometry & adjacency live into in-memory `Graph` nodes so all AiBo 6.0.3 subsystems work with zero `.graph` files.
   - `Graph::SaveGraphData()` saves `.tnav`; `GraphAnalyze::Start()` (`src/analyze.cpp`) regenerates PureNav3D `.tnav` immediately instead of running the legacy `.graph` analyzer.
2. **SIMA-2 Embodied Locomotion + DoorVision (`src/human_autonomous.cpp`)**
   - Area-based A* + Simple Stupid Funnel String-Pulling across full `NavArea` portals.
   - Straight-Corridor Lock (`< 20°`), Anti-180 U-Turn Commitment Guard (`2.5s`), Teammate Separation Steering (`< 72u`), Pie-Slicing Camera & Pre-Aim (`< 150u` corner look-ahead + `RoundSelfImprover` threat yaw), and NavArea tactical risk feedback on kill/death/round end.
   - **DoorVision**: Real-time 13-ray 3D volumetric doorway/window/box gap scanner (`-90°..+90°`, waist/chest/upper + `±14u` lateral hull width), automatic Crouch-Jump ledge/B-Window vaulting (`vault_duck_until`), and stuck recovery.
3. **GoldSrc Exact `PM_AirAccelerate` BHOP + `1.18x` SGS Speedcap Guard (`src/human_autonomous.cpp`)**
   - Exact GoldSrc air-strafe lead angle (`accel_cap = 10 * max_spd * dt`, `opt_current = max(0, 30 - accel_cap)`), `720°/s` air turn steering, `1.18x` speedcap SGS duck guard on landing, and post-`ReprojectCommand` pure air-strafe preservation (`forward=0`, `side=±max_spd`).

## Installation (Windows HLDS / CS 1.6 Metamod)

1. Copy `build/win32/AiBo.dll` to `cstrike/addons/aibo/dlls/AiBo.dll`.
2. In `cstrike/addons/metamod/plugins.ini`:
   ```ini
   win32 addons/aibo/dlls/AiBo.dll
   ```

## Build & Test

```bash
# Win32 DLL (MinGW-w64)
cmake -S . -B build_win32 -G Ninja \
  -DCMAKE_TOOLCHAIN_FILE=cmake/toolchains/windows-x86-mingw.cmake \
  -DAIBO_WITH_TLS=OFF -DAIBO_WITH_AMXX=OFF
cmake --build build_win32 --parallel
python3 tools/check_dll.py build_win32/AiBo.dll

# Hybrid PureNav3D + DoorVision + BHOP C++17 Unit Test
g++ -std=c++17 -O2 -Wall -Wextra -Werror -Iinc \
  tests/hybrid_purenav_sima2_bhop_test.cpp src/nav_mesh.cpp -o hybrid_test && ./hybrid_test
```
