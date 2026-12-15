# GRID Legends Enhanced

A drop-in quality-of-life mod for **GRID Legends** (PC). Everything runs in memory via `d3d12.dll`—no game files are modified.

## Features

- **Per-Camera Field of View** (`Options → Gameplay → Field of View`): Set an independent FOV (`30–120`) for every driving camera—Bumper, Bonnet, Dash, Pillar, Cockpit, Near Chase, and Far Chase—while preserving dynamic speed FOV.
- **Pause While Unfocused Toggle** (`Options → Gameplay → Pause While Unfocused`): Toggle whether active races automatically pause when alt-tabbing or losing window focus (`PauseWhileUnfocused = true` in `[General]` of `gridlegends_enhanced.ini`), without disabling audio/overlay handling.
- **Autosave Settings Toggle** (`Options → Gameplay → Autosave Settings`): Optional auto-apply & save when backing out of **Gameplay** (all tabs + mod Gameplay/OSD settings, while still prompting on in-race Difficulty changes), **Audio**, and **Controls → Edit Device** (`AutosaveSettings = false` in `[General]` of `gridlegends_enhanced.ini`; excludes **Video**, **Vehicle Tuning**, and **Race Creator**).
- **AI Vehicle Collision Fix** (`Options → Gameplay → AI Vehicle Collision Fix`): Reduces AI collision and recovery advantages against the player with four presets (**Off**, **Fair**, **Raw Physics**, and **Custom (INI)**) and live-reloaded `[CollisionFix]` overrides in `gridlegends_enhanced.ini`.
  - **Fair** equalizes collision assist, removes AI anti-slide grip and player-target bias, and adds post-impact steering/recovery reaction limits while keeping vanilla AI pace.
  - **Raw Physics** removes collision assist, AI barge/aggression, AI assists, and hidden power/catchup tyre-force boosts, and upgrades AI to full `960 Hz` physics.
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
