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
- **Live Rendered FOV Pointer Path (Works for ALL 7 Driving Cameras):**
  - `beh = [activeCam + 0x1E0]`
  - `behParams = [beh + 0x20]`
  - **`*(float*)(behParams + 0x1C)`** = **live horizontal FOV in radians** (`1.39626 rad = 80.0°` for Bumper/Bonnet/Dash/Pillar/NearChase/FarChase; `1.62316 rad = 93.0°` for Cockpit). Recomputes `activeCam + 0x194/+0x198` (`2 * tan(fovRad / 2)`) dynamically!

### Driving Camera Options (7 Views)
Localization table in `.srdata` at `exe + 0x1A17098..0x1A170C8`:
| Slot | Localization Key | `car_0!general$` Name(s) | Behaviour Class | Vanilla `behParams+0x1C` |
|---|---|---|---|---|
| `0` | `lng_bumper_camera` | `CamBumper` (`_left`, `_right`, `_reverse`) | `MountedBehaviourComponent` | `1.39626 rad` (`80°`) |
| `1` | `lng_bonnet_camera` | `CamBonnet` (`_left`, `_right`, `_reverse`) | `MountedBehaviourComponent` | `1.39626 rad` (`80°`) |
| `2` | `lng_dash_camera` | `CamDash` (`_left`, `_right`, `_reverse`) | `HeadBehaviourComponent` | `1.39626 rad` (`80°`) |
| `3` | `lng_pillar_camera` | `CamPillar` | `HeadBehaviourComponent` | `1.39626 rad` (`80°`) |
| `4` | `lng_cockpit_camera` | `CamInterior` / `CamCockpit` | `HeadBehaviourComponent` | `1.62316 rad` (`93°` w/ slider) |
| `5` | `lng_nearchase_camera` | `CamChase` | `ChaseBehaviourComponent` | `1.39626 rad` (`80°`) |
| `6` | `lng_farchase_camera` | `CamChaseFar` | `ChaseBehaviourComponent` | `1.39626 rad` (`80°`) |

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
