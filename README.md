# GRID Legends Enhanced

A drop-in 64-bit runtime enhancement mod (`d3d12.dll`) for the PC version of **GRID Legends**. All features run in memory without modifying `GridLegends.exe` or game asset archives.

## Features
- **Native `Options → Gameplay → Field of View` Sub-Menu**: Replaces the vanilla Driver Head-only FOV slider (`55–95`) with a native clickable **`Field of View`** sub-menu inside **Options → Gameplay**, providing an independent **`30–120` (step `5`)** base horizontal FOV slider for every driving camera (preserving the game's dynamic speed-reactive FOV):
  - **Bumper**
  - **Bonnet**
  - **Dash**
  - **Pillar**
  - **Cockpit**
  - **Near Chase**
  - **Far Chase**
- **Native `Options → Video → Basic → Skip Intro` Toggle**: Adds a native **Skip Intro** (`Off` / `On`) toggle to **Options → Video → Basic** (persisted as `SkipIntro` in `gridlegends_enhanced.ini`). When enabled, skips the startup Codemasters logo video (`cm_logo.bk2`), legal notice, photosensitivity warning, and initial Press Any Button splash screen so the game proceeds straight to login/profile loading and **Connecting to online servers** (story/career cutscenes remain untouched).
- **Full Native Menu Integration**: Supports Apply, Back (`Esc`/`B` or `< Back (Gameplay)`), Restore Defaults (restores exact vanilla per-camera FOVs live), controller/keyboard/mouse navigation, and automatic persistence to `gridlegends_enhanced.ini`.
- **Optional Live Hotkeys**: `F6` toggle mod on/off, `F7`/`F8` adjust active camera FOV (`-5°`/`+5°`), `F9` reload `gridlegends_enhanced.ini`.

## Installation
1. Ensure `GridLegends.exe` is unmodified.
2. Copy `d3d12.dll` from `releases/` into your GRID Legends folder (next to `GridLegends.exe`).
3. Launch the game normally and configure settings in **Options → Gameplay → Field of View** and **Options → Video → Basic**.

To uninstall, delete `d3d12.dll` (and optionally `gridlegends_enhanced.ini` / `gridlegends_enhanced.log`) from your GRID Legends folder.

## Building from Source

**Requirements:** Windows x64, Python 3 (`py`), Visual Studio 2022/2026 (C++ Desktop x64 tools + CMake + Ninja). Set `GRIDLEGENDS_GAME_DIR` or pass `--game-dir <path>` if the game is installed outside the default path.

```powershell
py build_dll.py --stage    # Build x64 d3d12.dll and verify PE32+ exports
py build_dll.py --verify   # Verify hashes of GridLegends.exe and d3d12.dll
py build_dll.py --apply    # Build, verify exports, and install d3d12.dll
py build_dll.py --restore  # Remove d3d12.dll and confirm clean GridLegends.exe
```
