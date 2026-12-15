# GRID Legends Enhanced

A drop-in quality-of-life mod for **GRID Legends** (PC). Everything runs in memory via `d3d12.dll`—no game files are modified.

## Features

- **Per-Camera Field of View** (`Options → Gameplay → Field of View`): Independent FOV (`30–120`) for every driving camera (Bumper to Far Chase) while preserving dynamic speed FOV.
- **Pause While Unfocused** (`Options → Gameplay → Pause While Unfocused`): Choose whether races auto-pause when alt-tabbing or losing window focus.
- **Autosave Settings** (`Options → Gameplay → Autosave Settings`): Optionally auto-apply and save changes when backing out of **Gameplay**, **Audio**, and **Controls → Edit Device**.
- **AI Vehicle Collision Fix** (`Options → Gameplay → AI Vehicle Collision Fix`): Reduces AI collision and recovery advantages with **Off**, **Fair** (equalized collision assist, post-hit AI steering/recovery limits, vanilla pace), **Raw Physics** (`960 Hz` AI physics, no assists or catchup boosts), and **Custom** (`[CollisionFix]` in `gridlegends_enhanced.ini`) presets.
- **Dynamic HUD Motion & Speed Zoom** (`Options → Gameplay → On-Screen Display → HUD Motion`): Adds smooth 2D/3D HUD motion, roll rotation, and speed-based HUD zoom-out while keeping 3D car tags locked to vehicles.
- **HUD Curve** (`Options → Gameplay → On-Screen Display → HUD Curve`): Applies **Spherical**, **Visor**, or **Angled** projection (`0%–100%`) to the in-race HUD while leaving menus and world-space tags flat.
- **Customizable HUD Layout & Minimap** (`Options → Gameplay → On-Screen Display`): Live layout preview, global/per-element scale (`50%–150%`), safe zones, overlap prevention, 8-anchor positioning and alignment for all 13 HUD elements, driver icon/teammate info placement, and expanded minimap options (**Circle Expanded**, **Square**, **Full View**, auto-rotate, opacity, radius, and icon scaling).
- **Skip Intro** (`Options → Video → Basic → Skip Intro`): Skips startup logos, warnings, and the title screen straight to connecting online.
- **Modern Native Options Controls**: Right-aligned switches for booleans, floating dropdowns for multi-option lists (including Video Advanced, Resolution, and Music Track), and clutter-free sliders with inline numeric text input.
- **Simple Main Menu Options List**: Replaces the main **Options** 4×2 tile grid with a vertical menu that restores focus to your last-opened category.
- **Sponsor Progress Fixes & Keep Progress on Switch** (`gridlegends_enhanced.ini`): Prevents mid-race sponsor progress loss on restart/exit, fixes stale or desynced objective tracking, and preserves incomplete progress when switching sponsors.
- **Native UI Integration**: Full controller, keyboard, and mouse support, working Restore Defaults, and automatic persistence in `gridlegends_enhanced.ini`.

## Installation

1. Download `d3d12.dll` from the [Releases](https://github.com/bacsiemon/gridlegends-enhanced/releases) page.
2. Place `d3d12.dll` in your GRID Legends folder (next to `GridLegends.exe`).
3. Launch the game and adjust settings in **Options → Gameplay → Field of View**, **Options → Gameplay → On-Screen Display**, and **Options → Video → Basic**.

**Uninstall:** Delete `d3d12.dll` (and optionally `gridlegends_enhanced.ini` and `gridlegends_enhanced.log`) from your game folder.

<details>
<summary>Custom [CollisionFix] configuration (gridlegends_enhanced.ini)</summary>

Changes under `[CollisionFix]` in `gridlegends_enhanced.ini` hot-reload live in-game within ~0.5 s. Set `Preset` to `Vanilla` (`Off`), `Fair`, `RawPhysics`, or `Custom` (vanilla base + your overrides). Any uncommented key overrides its preset default.

**AI Grip, Power & Physics**
| Key | Default (`Fair` / `RawPhysics`) | Effect |
|---|---|---|
| `DisableAiAntiSlideGrip` | `true` / `true` | Disables AI-only `+10%` outward / `+5%` inward anti-slide lateral grip boost. |
| `AiAntiSlideGripOutward` / `AiAntiSlideGripInward` | `0.0` / `0.0` | Explicit `0.0–1.0` overrides for AI anti-slide lateral grip boosts. |
| `EqualizeAiPower` | `false` / `true` | Sets AI `powerModifier`/`Wet` to `1.0` and clamps per-frame AI tyre-force / catchup multiplier (`1.0x–1.15x`) to `1.0`. |
| `ForceAiFullPhysicsLod` | `false` / `true` | Raises AI physics tick rate from `300 Hz` (LOD2) to `960 Hz` (matching the player). |
| `DisableAiGripMultipliers` | `false` / `false` | Disables AI config lateral/longitudinal grip multipliers. |

**AI Recovery & Steering Limits**
| Key | Default (`Fair` / `RawPhysics`) | Effect |
|---|---|---|
| `AiCollisionReactionDelayMs` | `250` / `250` | Post-impact window (`0–2000` ms) suspending AI `0 ms` counter-steer PID and software TC after a player–AI hit. |
| `EqualizeAiSteeringClamp` | `true` / `true` | Applies the player's high-speed steering lock and slew-rate limiter to the impacted AI car during post-impact recovery (`2 × AiCollisionReactionDelayMs`), keeping unhit AI steering vanilla. |
| `DisableAiAssists` | `false` / `true` | Zeros AI software TC (`tcMin/MaxLevel`) and AI `ABS`/`ATC`/`ESP` assists. |
| `AiTcLevel`, `AiAssistAbs`, `AiAssistAtc`, `AiAssistEsp` | preset / `0.0` | Explicit `0.0–1.0` overrides for AI TC and driving assists. |
| `AiSteerAngVelFactor`, `AiSteerAngleFactorMax`, `AiSteerSlideFactor` | vanilla (`-0.4`, `2.7`, `0.5`) | Manual overrides for AI steering PID response. |

**AI Contact & Aggression**
| Key | Default (`Fair` / `RawPhysics`) | Effect |
|---|---|---|
| `EqualizeAiPlayerContact` | `true` / `true` | Equalizes player-targeted contact merge (`5.0 → 1.0`), collision offset power (`1.4 → 1.0`), and alongside-player braking. |
| `DisableAiBarge` | `false` / `true` | Disables AI barge, push chance, takeout chance, and aggressive contact reaction. |
| `DisableAiAggression` | `false` / `true` | Disables AI static and dynamic aggression systems. |
| `AiContactPlayerMergeFactor`, `AiAlongsidePlayerMult`, `AiCollisionOffsetMergeFactor`, `AiOffsetPowerMultiplier` | `1.0` / `1.0` | Fine-grained overrides for AI player-contact merge and alongside spacing. |

**Collision Assistance (`collision_assistance.*`)**
- `EnableComInterp` (`true` in `Fair`, `false` in `RawPhysics`), `ComInterpAIMin/Max`, `ComInterpHumanMin/Max`
- `MinMassScale`, `MaxMassScale`, `MinInertiaScale`, `MaxInertiaScale` (`1.0` in both `Fair` and `RawPhysics`)
- `AiBiasingPercentage` (`0.0` in both), `EnableDullAngularEffect` (`true` in `Fair`, `false` in `RawPhysics`), `MaxInertiaScaleDullAngularEffect`
- `EnableUpDirResolve`, `EnableAiVsAi`, `VehVsVehFrictionless`, `UpDirInterp`, `AbsTriggerSpeed`, `RelTriggerSpeed`, `MinAngle`/`MaxAngle`, `MinDistance`/`MaxDistance`, `MinVelocityToContactDelta`, `WheelToWheelFriction`/`Multiple`/`MaxImpulse`

**Diagnostics**
- `LogChanges = true` (logs preset/config transitions), `LogContacts = false` (verbose contact & post-hit telemetry; keep `false` for normal play), `ForceSymmetricScales = false`, `BypassNormalRewrite = false`.

**Example — `Fair` with catchup tyre-force boost disabled and shorter reaction delay:**
```ini
[CollisionFix]
Preset = Fair
EqualizeAiPower = true
AiCollisionReactionDelayMs = 150
```

</details>

<details>
<summary>Building from source</summary>

Requires Windows x64, Python 3 (`py`), and Visual Studio 2022/2026 (C++ Desktop x64 tools, CMake, Ninja). Set `GRIDLEGENDS_GAME_DIR` or pass `--game-dir <path>` if installed in a custom location.

```powershell
py build_dll.py --stage    # Build x64 d3d12.dll and verify exports
py build_dll.py --apply    # Build and install to game folder
py build_dll.py --restore  # Uninstall from game folder
```

</details>
