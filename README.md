# GRID Legends Enhanced

A drop-in quality-of-life mod for **GRID Legends** (PC). Everything runs in memory via `d3d12.dll`—no game files are modified.

## Features

- **Per-Camera Field of View** (`Options → Gameplay → Field of View`): Set an independent FOV (`30–120`) for every driving camera—Bumper, Bonnet, Dash, Pillar, Cockpit, Near Chase, and Far Chase—while preserving dynamic speed FOV.
- **Dynamic HUD Motion & Speed Zoom** (`Options → Gameplay → On-Screen Display → HUD Motion`): Adds smooth 2D + subtle 3D HUD motion and GRID 2-style gradual speed-based HUD zoom-out, with 4 independent `0–100` sliders (**2D Horizontal**, **2D Vertical**, **3D Motion**, and **Speed Zoom Out**) while keeping 3D world-space car driver tags locked onto vehicles.
- **Skip Intro** (`Options → Video → Basic → Skip Intro`): Skip startup logos, warnings, and the initial title screen to jump straight to connecting online (story/career cutscenes are unaffected).
- **Modern Native Options Controls** (Gameplay, Video Basic & Advanced, Audio, Controls):
  - True boolean settings (`Disabled / Enabled`, `Off / On`) use a sleek native Switch + Label right-aligned on the row.
  - Multi-option settings (including 2-option non-boolean choices, scrollable Resolution / Music Track lists, and all Video Advanced settings) open a native floating dropdown combo box with automatic upward flipping, keyboard/gamepad hold-repeat navigation, native hover audio, and Esc/B dismissal.
  - Sliders hide cluttered `< >` arrows while preserving full keyboard, controller, and mouse drag support.
- **Simple Main Menu Options List**: Replaces the main menu **Options** tab's 4×2 tile grid with a clean vertical list using native menu buttons, while restoring focus to the last-opened category when returning from a sub-screen.
- **Sponsor Progress Bug Fixes & Keep Progress on Switch** (`FixSponsorProgress = true`, `KeepSponsorProgressOnSwitch = true` in `gridlegends_enhanced.ini`): Prevents mid-race completed sponsor objectives from being wiped on race restart/exit before post-race commit, refreshes stale `RepeatComponent` (`0/3`) progress on save load, self-heals inactive sponsor objective tracking desyncs, fixes entitlement-revoked cleanup and `HitTotalRequirement` baseline drift, and preserves incomplete objective progress (skipping the reset confirmation popup) when switching sponsors.
- **Native UI Integration**: Full controller, keyboard, and mouse support, working Restore Defaults, and automatic settings persistence in `gridlegends_enhanced.ini`.

## Installation

1. Download `d3d12.dll` from the [Releases](https://github.com/bacsiemon/gridlegends-enhanced/releases) page.
2. Place `d3d12.dll` in your GRID Legends folder (next to `GridLegends.exe`).
3. Launch the game and adjust settings in **Options → Gameplay → Field of View**, **Options → Gameplay → On-Screen Display → HUD Motion**, and **Options → Video → Basic**.

**Uninstall:** Delete `d3d12.dll` (and optionally `gridlegends_enhanced.ini` and `gridlegends_enhanced.log`) from your game folder.

<details>
<summary>Building from source</summary>

Requires Windows x64, Python 3 (`py`), and Visual Studio 2022/2026 (C++ Desktop x64 tools, CMake, Ninja). Set `GRIDLEGENDS_GAME_DIR` or pass `--game-dir <path>` if installed in a custom location.

```powershell
py build_dll.py --stage    # Build x64 d3d12.dll and verify exports
py build_dll.py --apply    # Build and install to game folder
py build_dll.py --restore  # Uninstall from game folder
```

</details>
