# GRID Legends Enhanced

A drop-in 64-bit runtime enhancement mod (`d3d12.dll`) for the PC version of **GRID Legends**. All features run in memory without modifying `GridLegends.exe`.

## Planned & Current Features
- **Per-Camera Field of View (`Field of View (Camera Options)`)**: Independent FOV settings for each camera view (Bumper, Bonnet, Cockpit, Dashboard, Chase Near, Chase Far) with persistent `.ini` settings (`gridlegends_enhanced.ini`) and live hotkeys (`F6` toggle, `F7`/`F8` adjust, `F9` reload config).
- **Built-In Runtime Discovery Probes**:
  - `F10` (`Shift+F10` reset): Isolate the live FOV float address and static pointer candidates (`65` → `55` → `75` → `85`).
  - `F11` (`Shift+F11` reset): Isolate the live Active Camera ID and nearby camera struct FOV floats.
  - `F12`: Probe `Options → Gameplay` UI strings and runtime objects in memory.

## Installation
1. Ensure `GridLegends.exe` is unmodified.
2. Copy `d3d12.dll` from `releases/` into your GRID Legends folder (next to `GridLegends.exe`).
3. Launch the game normally. `gridlegends_enhanced.ini` and `gridlegends_enhanced.log` are generated automatically in the game folder on first launch.

To uninstall, delete `d3d12.dll` (and optionally `gridlegends_enhanced.ini` / `gridlegends_enhanced.log`) from your GRID Legends folder.

## Building from Source

**Requirements:** Windows x64, Python 3 (`py`), Visual Studio 2022/2026 (C++ Desktop x64 tools + CMake + Ninja). Set `GRIDLEGENDS_GAME_DIR` or pass `--game-dir <path>` if the game is installed outside the default path.

```powershell
py build_dll.py --stage    # Build x64 d3d12.dll and verify PE32+ exports
py build_dll.py --verify   # Verify hashes of GridLegends.exe and d3d12.dll
py build_dll.py --apply    # Build, verify exports, and install d3d12.dll
py build_dll.py --restore  # Remove d3d12.dll and confirm clean GridLegends.exe
```
