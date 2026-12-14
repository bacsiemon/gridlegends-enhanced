# GRID Legends Enhanced

A drop-in quality-of-life mod for **GRID Legends** (PC). Everything runs in memory via `d3d12.dll`—no game files are modified.

## Features

- **Per-Camera Field of View** (`Options → Gameplay → Field of View`): Set an independent FOV (`30–120`) for every driving camera—Bumper, Bonnet, Dash, Pillar, Cockpit, Near Chase, and Far Chase—while preserving dynamic speed FOV.
- **Pause While Unfocused Toggle** (`Options → Gameplay → Pause While Unfocused`): Toggle whether active races automatically pause when alt-tabbing or losing window focus (`PauseWhileUnfocused = true` in `[General]` of `gridlegends_enhanced.ini`), without disabling audio/overlay handling.
- **Autosave Settings Toggle** (`Options → Gameplay → Autosave Settings`): Optional auto-apply & save when backing out of **Gameplay** (all tabs + mod Gameplay/OSD settings, while still prompting on in-race Difficulty changes), **Audio**, and **Controls → Edit Device** (`AutosaveSettings = false` in `[General]` of `gridlegends_enhanced.ini`; excludes **Video**, **Vehicle Tuning**, and **Race Creator**).
- **Dynamic HUD Motion & Speed Zoom** (`Options → Gameplay → On-Screen Display → HUD Motion`): Adds smooth 2D + subtle 3D HUD motion, roll rotation, and GRID 2-style gradual speed-based HUD zoom-out, with 4 independent `0–100` sliders (**2D Horizontal**, **2D Vertical**, **3D Motion**, and **Speed Zoom Out**) and a **Rotation** toggle while keeping 3D world-space car driver tags locked onto vehicles.
- **HUD Curve** (`Options → Gameplay → On-Screen Display → HUD Curve` & `Curve Strength`): Applies a customizable **Spherical**, **Visor**, or **Angled** cockpit/visor projection (`0%–100%` strength, or `Off`) to the in-race HUD (`HudCurve` / `HudCurveStrength` in `[HUD]` of `gridlegends_enhanced.ini`), leaving Pause/Options menus and world-space vehicle tags flat.
- **Customizable HUD Layout, Alignment, Safe Zone, UI Scale & Minimap Options** (`Options → Gameplay → On-Screen Display`): Places **Visibility** (renamed from `Full`), **HUD Motion**, and global controls (**Custom HUD Positions**, **Global HUD Scale** `50%–150%`, **Safe Zone Width** `50%–100%`, **Safe Zone Height** `70%–100%`, **Prevent Overlap**, and **Preview**) at the top of the **On-Screen Display** tab with a live visual preview (**Panel (Boxes)**, **Panel (Actual HUD)**, **Full-Screen (Boxes)**, **Full-Screen (Actual HUD)**, **Both (Boxes)**, **Both (Actual HUD)**, or **Off**) visible as you browse, hover, or adjust. Each of the 13 HUD element submenus (**Race Positions**, **Proximity**, **Drift Score**, **Racecraft Feed**, **Messages**, **Timing**, **Banked Racecraft**, **Speedometer**, **Flashback Counter**, **Teammate Controls**, **Teammate Info**, **Mini Map**, and **Objectives**, ordered clockwise from Top Left) houses its vanilla On/Off toggle (where applicable), **Element Scale** (`50%–150%`), and **Reset to Default**, alongside 8 selectable anchors and aspect-ratio-normalized vertical coordinates (`178 × 100` on 16:9, automatically adapting to 16:10 / 21:9 / 32:9) for repositionable elements (**Proximity** is scale-only), per-element **Alignment** / **Mirror**, **Driver Icon** placement (*Default*, *Hanging*, *Before Name*, *After Name*, *After Gap*), **Teammate Info** placement (*Below D-pad Controls*, *Under Race Positions*, *Floating*, *Off*), and **Mini Map** customization (**Minimap Type**: *Default*, *Circle Expanded*, *Square*, *Full View (Gran Turismo)*; **Auto Rotate**; **Background Opacity** `0%–100%`; **Radius** `100%–500%`; **Icon Size** `25%–200%`; **Auto-Scale Icons**).
- **Skip Intro** (`Options → Video → Basic → Skip Intro`): Skip startup logos, warnings, and the initial title screen to jump straight to connecting online (story/career cutscenes are unaffected).
- **Modern Native Options Controls** (Gameplay, Video Basic & Advanced, Audio, Controls):
  - True boolean settings (`Disabled / Enabled`, `Off / On`) use a sleek native Switch + Label right-aligned on the row.
  - Multi-option settings (including 2-option non-boolean choices, scrollable Resolution / Music Track lists, and all Video Advanced settings) open a native floating dropdown combo box with automatic upward flipping, keyboard/gamepad hold-repeat navigation, native hover audio, and Esc/B dismissal.
  - Sliders hide cluttered `< >` arrows while adding inline numeric text input (click the value or press Enter to type, select, copy/paste, and clamp directly to range) alongside full keyboard, controller, and mouse drag support.
- **Simple Main Menu Options List**: Replaces the main menu **Options** tab's 4×2 tile grid with a clean vertical list using native menu buttons, while restoring focus to the last-opened category when returning from a sub-screen.
- **Sponsor Progress Bug Fixes & Keep Progress on Switch** (`FixSponsorProgress = true`, `KeepSponsorProgressOnSwitch = true` in `gridlegends_enhanced.ini`): Prevents mid-race completed sponsor objectives from being wiped on race restart/exit before post-race commit, refreshes stale `RepeatComponent` (`0/3`) progress on save load, self-heals inactive sponsor objective tracking desyncs, fixes entitlement-revoked cleanup and `HitTotalRequirement` baseline drift, and preserves incomplete objective progress (skipping the reset confirmation popup) when switching sponsors.
- **Native UI Integration**: Full controller, keyboard, and mouse support, working Restore Defaults, and automatic settings persistence in `gridlegends_enhanced.ini`.

## Installation

1. Download `d3d12.dll` from the [Releases](https://github.com/bacsiemon/gridlegends-enhanced/releases) page.
2. Place `d3d12.dll` in your GRID Legends folder (next to `GridLegends.exe`).
3. Launch the game and adjust settings in **Options → Gameplay → Field of View**, **Options → Gameplay → On-Screen Display**, and **Options → Video → Basic**.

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
