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

---

## Native `Options → Video` (`OptionsVideoScreen` / `SmartScreen`)

### Engine UI Helper RVAs
- `0x00361AA0`: `SetToggleValue(void* toggleWidget, uint8_t val)` (`0` = Off, `1` = On; updates visual label & invokes callback)
- `0x00424240`: `OptionsVideoScreen` widget hover/focus animation callback (`play_hover_on`, registered via `toggleWidget->vtable[+0x90]`)
- `0x0043F2F0`: `CreateBoolToggleWidget(panel, elemPath, &optionsVec)` (used by `0x4DEFC0` with `lng_options_disabled` / `lng_options_enabled`)
- `0x004A1FE0`: `OptionsVideoScreen::Init` (`SetInfoPanelCallback` → `0x4A37F0` Tab 0 Basic → `0x4A2910` Tab 1 Advanced → `0x4DFDE0` `SmartScreen::Instantiate`)
- `0x004DF800`: `AddSmartScreenBoolToggle(screen, void** outWidgetSlot, uint8_t tabIdx, SmartScreenConfig* cfg, EngineUiString* label, CmuiFunc* onValueChanged, CmuiFunc* postCreateCb)`

### Writable `.srdata` Hook Slots (`OptionsVideoScreen`)
| Purpose | VTable RVA | Init Guard RVA | Original Invoke RVA |
|---|---|---|---|
| `InfoPanelFn` (captures `SmartScreenConfig*` & `screen*` before tabs populate) | `0x1A77CA0` | `0x1A77CC0` | `0x499250` |
| Tab 1 (Advanced) First Unconditional Widget (`move` fires after Tab 0 Basic finishes) | `0x1A77FE8` | `0x1A78008` | `0x499460` → `0x49D640` |
| `OnApply` | `0x1A77C28` | `0x1A77C48` | `0x499150` → `0x49A9C0` |
| `OnBack` | `0x1A77C50` | `0x1A77C70` | `0x4992F0` → `0x49BBF0` |
| `OnRestoreDefaults` | `0x1A77C78` | `0x1A77C98` | `0x499410` → `0x49CDC0` |

---

## Startup Flow (`BootFlow` & Intro Screens)
- **`BootFlow` State Machine (`0x608000` `OnEnterState`, `0x608C50` `Update`, `0x6079D0` `SetState`, state byte at `[bootFlow + 0x30]`):**
  - `2` `Screen_PublisherLogo` → `3` `Screen_DeveloperLogo` (`VideoScreen`, `codemasters_splash_screen` / `cm_logo.video`) → `4` `Screen_LegalScreen` (`LegalScreen`) → `5` `Screen_AntiEpileptic` (`AntiEpilepticScreen`) → `6` `Screen_PressStart` (`SplashScreen`, updated in `0x60A060`) → `11`/`12` `WaitLogin`/`WaitLoadProfile` → `14` `ProfileLoaded` → `15` `InitOnlineServices` ("Connecting to online servers") → `18` `EnterFrontend`.
- **Intro Screen Details (all 4 share 38-slot `Screen` primary vtable: slot `1` `+0x08` dtor, slot `14` `+0x70` `Update`, slot `28` `+0xE0` `GetOpenAnimName`, slot `29` `+0xE8` `GetCloseAnimName`):**
  - `VideoScreen` (`0x501D10` ctor, vtable `0x14EDE60`, `0x502590` `OnOpen`, `0x502BB0` `Update`): `capture[+0x08]` points to `VideoScreenParams` (`+0x08` `const char* screenName`, `+0x30` `int32_t videoCount`). Even with `videoCount = 0`, `codemasters_splash_screen.uitemplate`'s `screen_open` trigger starts `cm_logo.video` whose `cm_logo.xml` (`VideoMarkers`) fires `Set_State_video_game_music_off` (muting all game music permanently if interrupted before `CloseEvent` `Set_State_no_video`). Overriding slots `28`/`29` on the cloned heap vtable to return a non-existent state name (`"__glmod_skip"`) makes `ScreenManager` (`0x51855F` → `0x518732`) skip `screen_open`/`screen_close` completely so `cm_logo.video` never starts.
  - `LegalScreen` (vtable `0x14DD7D0`) & `AntiEpilepticScreen` (vtable `0x14D3F48`): share `Update` (`0x40B9C0`), which decrements `float` display timer at `[screen + 0x270]` and marks finished (`[screen + 0x268] = 0`) once `<= 0.0f`. Overriding slots `28`/`29` to `"__glmod_skip"` also eliminates `warning.uitemplate`'s 2.0s solid-black `screen_close` fade (`rect0`) before `SplashScreen`.
  - `SplashScreen` (`0x4E3DC0` ctor, primary vtable `0x14EA8A0`, native Start-Pressed handler `0x4E3D80` → `0x4E4CA0`, `OnResult` at `0x4E4BC0`): wait until `ScreenState` `[screen + 0x1B8] == 2` (`Open`, after `screen_open`/`dlc1_screen_open` finishes fading in the splash backdrop) and `[screen + 0x1D0] <= 0`, then invoke `0x4E3D80(&capture)` (with `capture = screen`) so `0x4E4CA0(screen)` runs, sets `[screen + 0x268] = 1`, and disables input while keeping the splash artwork visible through `InitOnlineServices` and `FrontendScene` loading (`[FrontendScene + 0x42B8] == 2` in State `18`).

### Audio & Music State (`AudioSystem` / Wwise Bank Groups)
- Global `AudioSystem*` pointer in `.srdata`: **`0x01A15550`** (primary vtable **`0x014905C8`**).
- `AudioSystem::GetState()` = `0x00157510` (reads `int32_t` at `[audio + 0x800]`).
- `AudioSystem::QueueState(audio, state)` = `0x00154390`; `AudioSystem::ProcessPendingStateQueue(audio)` = `0x00155F40`; `AudioSystem::SetState(audio, state)` = `0x0015D100`.
- Key state IDs (`[audio + 0x7F8]` bank group map & `audio/bank_memory_map.xml`):
  - `1` = `Set_State__boot` (`bankGroup 1`: `boot_media.bnk`, `boot_structures.bnk`, `external_sources.bnk`).
  - `2` = `Set_State__splash` (`bankGroup 2`: `FE` banks including `structures_persistent.bnk`, `music_persistent.bnk`, `music_fe.bnk`, `ui.bnk`, `ui_fe.bnk`). Event exists in `boot_structures.bnk`.
  - `3` = `Set_State_FE_Main` (`bankGroup 2`, posted by `FrontendFlow::OnStart` at `0x62D56B`). Event **only** exists in `structures_persistent.bnk` — so `SetState(audio, 2)` must transition `BankMgr` (`[audio + 0x7B8]`) to `bankGroup 2` before `SetState(audio, 3)` fires, otherwise Wwise drops `Set_State_FE_Main` while `structures_persistent.bnk` is still async-loading and main menu music stays silent.

### Writable `.srdata` Hook Slots (`BootFlow` Screen Factories)
| Screen Factory | VTable RVA | Init Guard RVA | Orig Invoke RVA | Orig Move / Destroy RVAs |
|---|---|---|---|---|
| `VideoScreen` (`cm_logo.video`) | `0x1A8D6B8` | `0x1A8D6D8` | `0x603FA0` | `0x603F50` / `0x604050` |
| `AntiEpilepticScreen` (`warning`) | `0x1A8D6E0` | `0x1A8D700` | `0x603BE0` | `0x26B270` / `0x26B4D0` |
| `LegalScreen` (`legal_screen`) | `0x1A8D708` | `0x1A8D728` | `0x603EA0` | `0x26B270` / `0x26B4D0` |
| `SplashScreen` (`splash_screen`) | `0x1A8D730` | `0x1A8D750` | `0x603C90` | `0x26B270` / `0x26B4D0` |
