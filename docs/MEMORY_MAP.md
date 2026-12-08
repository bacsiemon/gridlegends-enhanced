# GRID Legends Memory Map

## Target Binary Baseline
- **Executable:** `GridLegends.exe` (x64 `PE32+`, fixed base `0x140000000` in practice, code uses module-relative RVAs)
- **Size:** `438,845,000` bytes
- **SHA-256:** `46e0f90113df2358772798ca11a93d69f09354a871157c8bb02320cdcb53e0b1`
- **Protection:** Denuvo Anti-Tamper + EA Activation (`Core/Activation64.dll`, `dbdata.dll`). No kernel anti-cheat.

### Static PE Sections
| Section | RVA | Size | Runtime Protection | Notes |
|---|---|---|---|---|
| `.udata` | `0x00001000` | `0x01274000` | `PAGE_EXECUTE_READ` | Unpacked game code |
| `.rdata` | `0x01275000` | `0x00794000` | `PAGE_READONLY` | Read-only strings, vtables, constants |
| `.srdata` | `0x01A09000` | `0x00A42000` | `PAGE_READWRITE` | Writable globals & `CmuiFunc` static vtables |
| `.xdata` | `0x02558000` | `0x18686000` | `PAGE_EXECUTE_READWRITE` | Denuvo VM / protected stubs |

---

## Camera System (`NeCamera` & Behaviour Components)
- **Gameplay Global Singleton Pointer:** `[exe + 0x24051B0]`
- **Active `NeCamera*`:** `[[exe + 0x24051B0] + 0xE0]`
- **`NeCamera` VTable:** `exe + 0x182EF58`
- **`NeCamera` Struct Fields:**
  - `+0x10`: `const char* typeName` (`"Camera"`)
  - `+0x50`: `float baseFovDeg` — initial/unused base FOV in degrees (drives `+0xF4`/`+0xF8`, NOT the final rendered frustum!)
  - `+0x98`: `const char* camName` (e.g., `"car_0!general$CamChaseFar"`)
  - `+0xF4` / `+0xF8`: base `CameraState` frustum (`+0x60` sub-struct)
  - `+0x194` / `+0x198`: **final rendered `CameraState` frustum** (`+0x100` sub-struct, `2 * tan(fovRad / 2)`)
  - `+0x1E0`: `CameraBehaviourComponent*` (`MountedBehaviourComponent` `0x18482D0`, `HeadBehaviourComponent` `0x18481D0`, or `ChaseBehaviourComponent` `0x18480D0`)
- **Per-Frame FOV Pipeline (Works for ALL 7 Driving Cameras):**
  - `NeCamera::Update` (`0xCCA540`) → `NeCamera::UpdateFrame` (`0xCD7DE0`) → shared `BehaviourComponent::vtable[+0x88]` (`0xDD5A60`, used by `Mounted`, `Head`, and `Chase` components) → `behObj->vtable[+0xB8]` (`0xDF3B20` Chase / `0xDF3D70` Head / `0xDF3FC0` Mounted).
  - `behComp = [activeCam + 0x1E0]`, `behObj = [behComp + 0x20]` (`CarCameraBehaviour` base layout):
    - `+0x1C` (`float`): computed base horizontal FOV in radians — **overwritten every frame** by `vtable[+0xB8]` from `+0x20..+0x2C`.
    - `+0x20` (`uint8_t`): `useFovSliderCurve` (`1` = quadratic Bezier between `min`/`mid`/`max` using vanilla Gameplay slider `t`; `0` = uses `mid` directly).
    - **`+0x24` (`int32_t`): `fovMinDeg`** — base horizontal FOV min (degrees).
    - **`+0x28` (`int32_t`): `fovMaxDeg`** — base horizontal FOV max (degrees).
    - **`+0x2C` (`int32_t`): `fovMidDeg`** — base horizontal FOV mid/default (degrees).
    - `+0x150` (`float`): live output horizontal FOV in radians (base `+0x1C` plus dynamic speed-reactive delta from `0xDFAA90`, etc.), fed into `tanf` at `0xDD61FB` to write `activeCam + 0x194/+0x198`.
  - Writing the desired integer degree value to **`behObj + 0x24`, `+0x28`, and `+0x2C`** lets the game's own per-frame update compute the live FOV natively with zero race conditions and preserves dynamic speed-reactive FOV on top of the chosen base angle.

### Driving Camera Options (7 Views)
Localization table in `.srdata` at `exe + 0x1A17098..0x1A170C8`:
| Slot | Localization Key | `car_0!general$` Name(s) | Behaviour Class (`behObj` VTable) | Vanilla `(min/mid/max)` |
|---|---|---|---|---|
| `0` | `lng_bumper_camera` | `CamBumper` (`_left`, `_right`, `_reverse`) | `Mounted` (`0x1848F20`) | `80 / 80 / 80` (`useCurve=1`) |
| `1` | `lng_bonnet_camera` | `CamBonnet` (`_left`, `_right`, `_reverse`) | `Mounted` (`0x1848F20`) | `80 / 80 / 80` (`useCurve=1`) |
| `2` | `lng_dash_camera` | `CamDash` (`_left`, `_right`, `_reverse`) | `Head` (`0x1848C80`) | `80 / 80 / 80` (`useCurve=0`) |
| `3` | `lng_pillar_camera` | `CamPillar` | `Head` (`0x1848C80`) | `80 / 80 / 80` (`useCurve=0`) |
| `4` | `lng_cockpit_camera` | `CamInterior` / `CamCockpit` | `Head` (`0x1848C80`) | `55 / 75 / 95` (`useCurve=1`) |
| `5` | `lng_nearchase_camera` | `CamChase` (`_left`, `_right`, `_reverse`) | `Chase` (`0x18489F8`) | `80 / 80 / 80` (`useCurve=0`) |
| `6` | `lng_farchase_camera` | `CamChaseFar` (`_left`, `_right`, `_reverse`) | `Chase` (`0x18489F8`) | `80 / 80 / 80` (`useCurve=0`) |

---

## Native `Options → Gameplay` (`OptionsGameplayScreen` / `SmartScreen`)

### Engine UI Helper RVAs
- `0x0007D8B0`: `Noop()` (default `CmuiFunc` destroy/copy stub)
- `0x001D9970`: `CopyQword(dst, src)` (1-qword `CmuiFunc` copy/move)
- `0x00293B90`: `GetRootElement(obj, outPtr)`
- `0x0035C450`: `SetWidgetText(rootElem, labelObj, const char* text)`
- `0x003F4BC0`: `ConstructSlider(&outUnique, &elem, &sliderDesc)`
- `0x003F6980`: `SetSliderValue(slider, float val)` (clamps `[+0x1d8 .. +0x1dc]`, stores `[+0x1d0]`, invokes `[+0x230]`, refreshes visuals)
- `0x003F69F0`: `SetSliderOnValueChanged(slider, CmuiFunc* cb)`
- `0x0040FA40`: `CreateButtonWidget(screen, panel, elemPath, label, CmuiFunc* onClick, uint8_t flag)`
- `0x00461770` → `0x00469740`: `FormatFovSliderValue` (multiplies `val * 100.0f` → `"30"`..`"120"`)
- `0x0046A360`: Vanilla `CreateGameplayFovSlider` (hardcoded `min=0.55f`, `max=0.95f`, `step=0.05f`)
- `0x00471590`: `BindHoverInfoPanel(screen, widget, lngKey, flag)`
- `0x004DF6B0`: `AddSmartScreenWidget(SmartScreenConfig* cfg, int tabIdx, uint32_t widgetType, CmuiFunc* factory)` (`1` = button, `2` = combo/toggle, `3` = slider)
- `0x004DF7A0`: `SetInfoPanelCallback(SmartScreenConfig* cfg, const char* name, CmuiFunc* fn)`
- `0x004DFDE0`: `SmartScreen::Instantiate(screen, SmartScreenConfig* cfg, int initialTab)`
- `0x008C9A90`: `AttachWidget(panel, &uniquePtr)`
- `0x008CE9F0`: `FindElementByPath(panel, outPtr, const char* path)`
- `0x008D0D90`: `GetLocalizedString(screen, const char* lngKey)`
- `0x008DF5A0`: `UIElement::SetEnabled(elem, bool)`
- `0x008E3090`: `UIElement::SetVisible(elem, bool)`
- `0x008F8250`: `GetUiAllocator()`

### Writable `.srdata` Hook Slots (Zero `.text` Patching)
| Purpose | VTable RVA | Init Guard RVA | Original Invoke RVA |
|---|---|---|---|
| `InfoPanelFn` (fires right before `SmartScreen::Instantiate`) | `0x1A763D0` | `0x1A763F0` | `0x461710` |
| Vanilla Gameplay FOV Row Factory (Tab 0) | `0x1A76470` | `0x1A76490` | `0x4611F0` → `0x46A360` |
| `OnApply` | `0x1A76358` | `0x1A76378` | `0x461650` → `0x4696C0` |
| `OnBack` | `0x1A76380` | `0x1A763A0` | `0x4614D0` → `0x466F30` |
| `OnRestoreDefaults` | `0x1A763A8` | `0x1A763C8` | `0x4617C0` |
