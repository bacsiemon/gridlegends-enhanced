# GRID Legends Enhanced

A drop-in quality-of-life mod for **GRID Legends** (PC). Everything runs in memory via `d3d12.dll`—no game files are modified.

## Features

- **Per-Camera Field of View** (`Options → Gameplay → Field of View`): Set an independent FOV (`30–120`) for every driving camera—Bumper, Bonnet, Dash, Pillar, Cockpit, Near Chase, and Far Chase—while preserving dynamic speed FOV.
- **Skip Intro** (`Options → Video → Basic → Skip Intro`): Skip startup logos, warnings, and the initial title screen to jump straight to connecting online (story/career cutscenes are unaffected).
- **Native UI Integration**: Full controller, keyboard, and mouse support, working Restore Defaults, and automatic settings persistence in `gridlegends_enhanced.ini`.

## Installation

1. Download `d3d12.dll` from the [Releases](https://github.com/bacsiemon/gridlegends-enhanced/releases) page.
2. Place `d3d12.dll` in your GRID Legends folder (next to `GridLegends.exe`).
3. Launch the game and adjust settings in **Options → Gameplay → Field of View** and **Options → Video → Basic**.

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
