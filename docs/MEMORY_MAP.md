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
- `0x00374200`: `UIElement::DispatchEvent(elem, eventName, AnimDispatchCtx*)` (used with empty `CmuiFunc` vtable `0x01A0F318` to fire `"play_nav_back"`)
- `0x003F4BC0`: `ConstructSlider(&outUnique, &elem, &sliderDesc)`
- `0x003F6980`: `SetSliderValue(slider, float val)` (clamps `[+0x1d8 .. +0x1dc]`, stores `[+0x1d0]`, invokes `[+0x230]`, refreshes visuals)
- `0x003F69F0`: `SetSliderOnValueChanged(slider, CmuiFunc* cb)`
- `0x0040FA40`: `CreateButtonWidget(screen, panel, elemPath, label, CmuiFunc* onClick, uint8_t flag)`
- `0x00461770` → `0x00469740`: `FormatFovSliderValue` (multiplies `val * 100.0f` → `"30"`..`"120"`)
- `0x0046A360`: Vanilla `CreateGameplayFovSlider` (hardcoded `min=0.55f`, `max=0.95f`, `step=0.05f`)
- `0x0046C720`: `OptionsGameplayScreen::HasDifficultyChanged` (non-zero when Difficulty tab settings changed)
- `0x004706E0`: `OptionsGameplayScreen::ShowDialog(screen, &dlgSlot, kind)` (kind `10` = in-race difficulty restart/cancel modal)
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

- **Gameplay Primary VTable & Autosave State:** `OptionsGameplayScreen` primary vtable `0x014DF2A0` (44 slots; `[1]` dtor `0x0046B740`, `[14]` `Update` `0x004753D0`, `[38]` `CanSwitchTab` `0x0046F240`, `[39]` `OnTabChanged` `0x00470200`). Setting `[screen + 0x298] |= 4` and `[screen + 0x290] = 0` triggers the native apply+save+exit path (`0x0046CD10` + `0x00410940`) after `"play_nav_back"`, and setting bit `2` (`0x4`) inside `CanSwitchTab` autosaves before tab switch. Active dialogs sit at `+0x2C8` / `+0x2F0` / `+0x318` / `+0x340` / `+0x368`, and in-race difficulty-prompt guards sit at `+0xDF2` / `+0xDF4`.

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

## Native `cmui_kernel` Combo & Floating Dropdown Helpers (`dll/menus/options_combo_ui.cpp`)

### Verified Engine UI RVAs
- `0x000ACEC0` / `0x000AD280`: `InputMgr::GetMouseWheelUp(inputCtx)` (`vtable[8]`) / `GetMouseWheelDown(inputCtx)` (`vtable[9]`) — returns integer wheel ticks for the current frame (used by `ScrollerControl::Update` `0x8E7143`)
- `0x002A8A10`: `Control::GetFocusNode(control)` (vtable slot `3` `+0x18`; returns embedded `FocusNode*` at `control + 0x60`)
- `0x0035F670` → `0x00363050`: `ComboValueControl<T>::RefreshDisplay` (vtable slot `21` `+0xA8`; shared by all 30 `ComboValueControl<T>` subclasses with fixed `0x28`-byte `{T, EngineUiString}` vector at `[widget + 0x1D0..+0x1D8]`)
- `0x00371F40`: `EngineUiString::AssignCStr(engStr, const char*)`
- `0x003C0C70`: `ComboIndexControl<uint32_t>::SetIndex(widget, int32_t idx)` (primary vtable `0x14BF3C0`, model vtable `0x14BF2A8`; `[+0x1C8]=curIdx`, `[+0x1CC]=count`, `[+0x1D0]=forceFlag`, `[+0x1D8]=CmuiFunc onChanged`)
- `0x004983F0`: `OptionsVideoScreen::GetResolutionByIndex(screen+0x488, uint32_t outWH[2], videoCfg, uint32_t idx)` (read-only query; active config at `+0x4D8`, initial saved config at `+0x4A8`)
- `0x008C1850`: `TemplateBuilder::~TemplateBuilder(builder)`
- `0x008C9800`: `UIElement::AttachChild(parentElem, &uniqueElem)`
- `0x008CE900`: `UIElement::FindChildById(parentElem, const char* id)`
- `0x008D0D00` / `0x008D2D70`: `UIElement::GetHeight` (`+0x124`) / `GetWidth` (`+0x120`)
- `0x008D1260` / `0x008D1280`: `UIElement::IsEnabled` / `IsVisible`
- `0x008D3610`: `TemplateBuilder::Build(builder, &outUniqueElem)`
- `0x008D4410`: `UIElement::MarkChildLayoutDirty(parentElem)` (propagates `+0x305` `childLayoutDirty` up `[elem + 0x28]` parent chain; **early-returns immediately if `[rcx + 0x305] != 0` and stops at hidden ancestors `[cur + 0x268] == 0`** — never pre-set `[parent + 0x305] = 1` before calling it; to dirty deep/hidden subtrees cleanly across `Measure` `0x8CA190`, walk ancestors manually setting `+0x305 = 1` and `+0x304 = 1` on auto-sized ancestors `w < 0 || h < 0`)
- `0x008D4450`: `UIElement::MarkChildVisualDirty(parentElem)` (propagates `+0x301` `childVisualDirty` up `[elem + 0x28]` parent chain; same early-return on `[rcx + 0x301] != 0` and stops on hidden/zero-opacity ancestors)
- `0x008DCB50`: `UIElement::ScreenNormToLocalNorm(elem, outLocalNorm4, cursorNorm4)` (unprojects `[0..1]` screen cursor coords through the element's full transform matrix into normalized element-local coords; multiply `[0..1]` by `[rootElem + 0x2E0..+0x2E4]` for UI units)
- `0x008DECC0`: `FocusNode::SetOnNavigate(focusNode, CmuiFunc* cb)` (`uint8_t(capture, const int32_t* dirX, const int32_t* dirY)` at `[focusNode + 0x58]`; called by `FocusManager::Update` `0x904EB0` before spatial nav — returning `1` consumes directional input with native key-repeat)
- `0x008DF460` / `0x008E33D0`: `UIElement::SetHeight` / `SetWidth`
- `0x008DFB60`: `UIElement::SetMargin(elem, int8_t side, float val)` (`0`=top, `1`=bottom, `2`=left, `3`=right at `+0x12C..+0x138`)
- `0x008DFE30`: `UIElement::SetOpacity(elem, float opacity)` (clamps `[0..1]`, writes `+0x26C`, updates child effective opacity via `0x8D52C0` and marks visual dirty)
- `0x008E0400`: `Control::SetChangedOptionVisible(control, uint8_t visible)` (toggles `changed_option` diamond on Options / Tuning rows)
- `0x008E2800`: `UIElement::SetRotationZ(elem, float degrees)` (writes `+0x198`, marks transform dirty)
- `0x008D4530`: `UIElement::MarkTransformDirty(elem)` (propagates `+0x307` `childTransformDirty` up `[elem + 0x28]` parent chain while `[elem + 0x268] != 0`)
- `0x008E25A0` / `0x008E2660` / `0x008E2730` / `0x008E2A70` / `0x008E2B40`: `UIElement::SetPerspectiveEnabled` (`+0x1B0`, enables true 3D perspective projection in `0x900280`), `SetRotationX` (`+0x190`), `SetRotationY` (`+0x194`), `SetSkewX` (`+0x1A0`), `SetSkewY` (`+0x1A4`).
- `0x008D95B0` → `0x00900280`: `UIElement::RecalculateTransform` / `BuildTransformMatrix` — transform block at `[elem + 0x170..+0x1B0]`: `+0x170` scale (`float2`), `+0x180` pivot (`float2`), `+0x190` rotation (`float3` deg), `+0x1A0` skew (`float2` deg), `+0x1B0` 3D perspective flag (`uint8_t`); layout alignment bytes at `+0x128` (H) / `+0x129` (V), margins at `+0x12C..+0x138`, transform dirty flags at `+0x240` (bit 2 `0x04`) / `+0x306` (self) / `+0x307` (child).
- `0x008E4D70`: `BaseComboExtendedControl::Update` (vtable slot `14` `+0x70`; primary vtable has 26 slots `[0..25]`; drives `previous_arrow`/`next_arrow` force-press via `0x8DF0F0` → `SimpleButtonControl::Update` `0x8E55D0` for native 1-step Left/Right with repeat)
- `0x008E5FF0`: `ButtonControl::Update` (primary vtable `0x14C4160` slot `14`; checks `isFocused` `+0x1D0` and `acceptsCursorClick` `+0x1E4` before dispatching `cursor_click` → `"pressed"` / `Play_ui_confirm`)
- `0x008EEFA0` / `0x008EF1B0`: `TemplateBuilder::Init(builder, &tplHash)` / `TemplateRef::Init(&outHash, const char* templateId)` (`builder + 0x38/+0x39` = `halign`/`valign`, default `0x0303` stretch; set to `0x0000` for left/top so RefElements do not stretch hitboxes to screen edges, matching `0x3873DC`)
- `0x008F5DC0`: `InputMgr::GetMouseCursorNormalizedPos(inputCtx, float outNorm[4])` (returns normalized `[0..1]` cursor coords relative to `[screenRoot + 0x2D8]`)
- `0x008F63E0`: `InputMgr::GetActionAxis(inputCtx, &action, control)` (`float`, calls `inputMgr->vtable[4]`; used by `ScrollerControl` for `scroll_up` / `scroll_down` right-stick scrolling)
- `0x008F7860` / `0x008F78C0` / `0x008F7900` / `0x008F7A20`: `InputMgr::IsActionHeld` / `IsFocused` / `IsHovered` / `IsActionJustPressed`
- `0x00901560`: `FocusManager::SetFocus(inputCtx, control)`

### Verified Struct Offsets & Input Action `HashedString`s (`.rdata`)
- **`UIElement` / `TextElement`:** `+0x28` parent `UIElement*`, `+0x30` root `UIElement*`, `+0x38/+0x40` children vector, `+0x280` `uint32_t m_scissorMode` (`1=outer`, `2=inner`), `+0x2D8` computed layout `float4 (x, y, w, h)` in `1920×1080` UI space, `+0x300` `visualDirty` / `+0x301` `childVisualDirty`, `+0x303` `m_hasValidTransform` (bit 0), `RectElement +0x310` `uint32_t` packed `0xAABBGGRR` colour (`RectElement::UpdateVisuals` `0x8FFD40` checks `+0x300` before updating the render quad), `TextElement` primary vtable `0x01557030` (`BaseTextElement` `0x01554390`), `vtable[7]` (`+0x38`, `0x8E18B0`) `SetText(const char*)`, `+0x39C` `uint32_t m_justification` (`0=left`, `1=right`, `2=centre`, `3=justified`, parsed in `0x8FA54C..0x8FA685`, copied in `0x8B9F6B`), `+0x3C8` `IFontStyle*` (`vtable[4]` `+0x20` `GetFontScale`, `vtable[7]` `+0x38` `GetTracking`, `vtable[12]` `+0x60` `GetGlyph` returning struct with `xoffset/yoffset/width/height/xadvance` floats at `+0x40..+0x50`), `+0x4A0` / `+0x500` glyph cache bytes (clear to `0` + mark `+0x300`/`+0x304` dirty to force immediate re-justification).
- **`ButtonControl`:** `+0x1D0` `isFocused`, `+0x1E4` `acceptsCursorClick` (`uint8_t`, checked in `ButtonControl::Update` `0x8E5FF0`).
- **`BaseComboExtendedControl`:** `+0x20` `focusPtr*`, `+0x188` `previous_arrow` (`ButtonControl*`), `+0x190` `next_arrow` (`ButtonControl*`), `+0x1B8` `IComboModel*` (`vtable[0]=Next`, `[1]=Prev`, `[2]=GetCurrentIndex`, `[3]=GetOptionCount`).
- **Action `HashedString`s:** `select` (`0x149AF30`), `back` (`0x147B0B0`), `cursor_click` (`0x1553C70`), `navigate_left` (`0x1553C90`), `navigate_right` (`0x1553CA0`), `navigate_up` (`0x1553CD8`), `navigate_down` (`0x1553CE8`), `scroll_up` (`0x1553CF8`), `scroll_down` (`0x1553D08`).
- **Shared `AddSmartScreenBoolToggle` Writable `.srdata` Factory Slot:** VTable `0x1A79F48`, Init Guard `0x1A79F68`, Orig Invoke `0x4DE8A0` → `0x4DEFC0`, Orig Move `0x4DE7C0`, Orig Destroy `0x4DE7D0`.
- **Shared `BaseSliderExtendedControl` Track-Callback Writable `.srdata` Slot (`0x8B9C68`):** VTable `0x1B03F28`, Init Guard `0x1B03F48`, Orig Invoke `0x8ADF50`, Orig Copy/Move `0x1D9970`, Orig Destroy `0x7D8B0`. `copy()` fires once per constructed slider with `srcCapture[0] = BaseSliderExtendedControl*` (after `previous_arrow` `+0x188` and `next_arrow` `+0x190` are attached).
- **`BaseSliderExtendedControl` (`0x1555530`) / `SliderExtendedControl<float>` (`0x14D2038`, 22 primary slots) / `SliderExtendedControl<uint32_t>` (`0x14E2A58`, 22 primary slots) (`dll/menus/slider_text_input.cpp`):** Primary slots `[1]` dtor, `[10]` `GetRootElement`, `[14]` `Update` (`0x8E51E0`), `[21]` `RefreshDisplay` (`0x3F6400` float / `0x47FAF0` uint32). Fields: `+0x198` `SliderTrackBar*` (vtable `0x1555600`, 21 slots `[0..20]`, `Update` `0x8E4F90`, `m_trackBtn` at `+0x188` and `m_thumbBtn` at `+0x190` with hover/press flags `& 6` at `+0x140`), `+0x1C0` `ISliderModel*`, `+0x1D0` `curVal`, `+0x1D8` `minVal`, `+0x1DC` `maxVal`, `+0x1E0` `step`, `+0x1E8..+0x1F0` `CmuiFunc formatter` (empty vtables `0x1A18140` float / `0x1A1B3C8` uint32), `+0x230..+0x238` `CmuiFunc onValueChanged` (empty uint32 vtable `0x1A105E0`), `+0x278` `const char* valueElemId` (`"value"`). Sync helper `0x8E8BA0` updates `SliderTrackBar` and calls `RefreshDisplay`.
- **`IUIInputProvider` (`[inputCtx + 0x10]`, real heap vtable `0x014D1AF0`, 17 slots `[0..16]`):** `[0]` `IsActionDown(mgr, const HashedString*)`, `[1]` `IsActionJustPressed(mgr, const HashedString*)`, `[2]` `IsActionHeld(mgr, const HashedString*)`, `[4]` `GetActionAxis(mgr, const HashedString*)`, `[5]` `GetActiveInputMode(mgr)` (returning `0xFF` causes `FocusManager::Update` `0x904EB0` to freeze navigation without dropping active focus), `[8]` `GetMouseWheelUp(mgr)`, `[9]` `GetMouseWheelDown(mgr)`. When a modal dialog is open, `0x008E5EF0` passes a stack-allocated `NullInputProvider` (`0x01554130`) that must NOT be hooked.
- **`UIElement::m_childrenCS` (`+0x2A0`):** Lock/unlock via `0x906640` / `0x906950` when reordering children in `[elem + 0x38..+0x40]`; effective visibility byte at `[elem + 0x269]`.
- **Shared `BaseComboExtendedControl` Arrow `onClick` Writable `.srdata` Slots (`0x8B80D6..0x8B8190`):** Prev VTable `0x1B044F0` / Guard `0x1B04510` (orig `0x8ADFF0` → `0x8C2C90`), Next VTable `0x1B04518` / Guard `0x1B04538` (orig `0x8AE350` → `0x8C2E00`). `SimpleButtonControl` repeat timer at `[arrow + 0x228]` (`+0x00` `initialDelay`, `+0x10` `elapsedHeld`).
- **`OptionsVideoScreen` `ComboIndexControl<uint32_t>` Tables (read-only):** `+0x3B8` Display Device (`1..N`), `+0x3C8` Resolution (`0x4983F0`), `+0x3F0` Graphics Preset (`[+0x5A8..+0x5B0]`, stride `0x590`, `isCustom` byte at `+0x970`), `+0x3E0`→`[+0x5C8]`, `+0x3E8`→`[+0x5E8]`, `+0x3F8..+0x480` (step `8`) → `[+0x608..+0x828]` (step `0x20`, stride `0x40`, qword `+0x00` = `lng_*` key).
- **`OptionsAudioScreen` (`0x480C20`) Writable `.srdata` Slots:** `OnApply` (`0x1A773B8` / `0x1A773D8`, orig `0x47A780`), `OnBack` (`0x1A773E0` / `0x1A77400`, orig `0x47A860`), `OnRestoreDefaults` (`0x1A77408` / `0x1A77428`, orig `0x47A870`), `InfoPanelFn` (`0x1A77458` / `0x1A77478`, orig `0x47A7B0`). `Music Track` uses `ComboValueControl<uint32_t>` populated from `[screen + 0x3E0]`. `HasChanges` sits at `0x00480AE0`, flags at `[screen + 0x2B8]` (bit `1` = Apply+Back), and active dialog handle at `[screen + 0x3B0]`.
- **`EditDeviceScreen` (`0x48A770`, Options → Controls → Edit Device) Writable `.srdata` Slots:** `OnApply` (`0x1A776D8` / `0x1A776F8`, orig `0x4823D0`), `OnBack` (`0x1A77700` / `0x1A77720`, orig `0x482150`), `InfoPanelFn` (`0x1A77778` / `0x1A77798`, orig `0x4822D0`), FFB BoolToggle (`0x1A77A20` / `0x1A77A40`, orig invoke `0x482440` → `0x4852B0`, move `0x482430`, destroy `0x47A790`). Primary vtable `0x014E2CA8` (44 slots; `[1]` dtor `0x00486D00`, `[14]` `Update` `0x0048BC80`, `[38]` `CanSwitchTab` `0x00488BD0`); `ValidateBindings` sits at `0x004874A0`, `HasChanges` at `0x00489DD0`, `openCount` at `[screen + 0x1D0]`, Apply-pending flag at `[screen + 0x2D0]` (bit `0`), and modal dialogs at `+0x350..+0x440` (stride `0x28`).
- **Reusable Native Templates (`ui_templates.erp`):** `season_reward_level_pill` (single `block_colour.tga` `RectElement`, zero children/animations), `objective_entry` (single `roboto_25` MSDF `TextElement` `objective_text`, no background), `smart_button` (`422×48` native menu list button with blur + `smart_pill_bg_420x48_highlight.tif` + `roboto_22` `label`), `smart_button_990x48` (native Options row button with `row_unhighlight` / `row_highlight` / `roboto_22` `label`).

---

## Native Main Menu Options Tab (`FrontendTabOptionsScreen` / `frontend_tab_options.uitemplate`)
- **Creator & Constructor:** `0x0064A190` (allocates `0x5E0` bytes) → `0x00476DA0` (`FrontendTabOptionsScreen` ctor, primary vtable `0x014E1340`, `Update` `0x00477E50`, `dtor` `0x00476FB0`).
- **Init & Button Setup:** `0x00477340` (`Init`) calls `0x00477960` (`AddOptionButton`, switch jump table at `0x00477D44`) for all 8 tiles (`gameplay_panel`, `controls_panel`, `video_panel`, `audio_panel`, `legal_panel`, `credits_panel`, `ea_account_panel`, `save_management_panel`), saves the first button to **`[screen + 0x590]`**, calls `0x00477000` (`SetupBackPrompt`), and then passes `[screen + 0x590]` to `0x00410B10` (`SetInitialFocus`).
- **Result Enum (`[screen + 0x268]`, string table `0x01A1B120`) & Original Click RVAs:**
  - `0` `ConfigureGameplay` (`0x00410EC0`), `1` `ConfigureControls` (`0x00416C60`), `2` `ConfigureVideo` (`0x00476C40`), `3` `ConfigureAudio` (`0x00476CD0`), `4` `ViewLegal` (`0x00476D10`), `5` `ViewCredits` (`0x00476D50`), `6` `ViewPrivacyAndEULA` (`0x00476C00`), `7` `SaveManagement` (`0x00476C90`), `8` `Back` (`0x00476D90` → `0x00476F00`).
- **Writable `.srdata` Hook Slot (`SetupBackPrompt` `CmuiFunc` in `0x00477000`):**
  - VTable `0x01A77130`, Init Guard `0x01A77150`, Orig Invoke `0x00476D90`, Orig Copy/Move `0x001D9970`, Orig Destroy `0x0007D8B0`.
  - Intercepting `move` captures `FrontendTabOptionsScreen*` right after the 8 grid tiles are built and right before `[screen + 0x590]` is passed to `SetInitialFocus` (`0x00410B10`), allowing `dll/menus/main_menu_options_list.cpp` to hide/disable the 8 tiles, instantiate 8 native `smart_button` list rows (`422×48` at `x=110, y=208`, step `50`), and redirect `[screen + 0x590]` to the initial list button.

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
- **Direct Wwise UI Event Posting (`0x00622E83..0x00622EB6`):** `AudioSystem::vtable[31]` (`+0xF8` = `0x00157E90`) returns `SoundEmitter*` at **`[audio + 0x5E0]`**; default `AkGameObjectID` (`uint32_t`) lives at **`exe + 0x01B049F4`**. Calling `emitter->vtable[3]` (`+0x18`) as `PostEvent(emitter, eventName, 0, 0, 0, 0, 0, defaultObjId)` posts any loaded Wwise UI event (e.g. `"Play_ui_navigation_mainMenu_cursor"`).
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

---

## In-Race HUD Screens, HUD Motion & Customizable HUD Layout (`dll/hud/hud_motion.cpp`, `hud_layout.cpp`, `hud_element_align.cpp`, `hud_layout_preview.cpp`, `minimap_circle.cpp`, `minimap_behavior.cpp`)
- **Primary `HudScreen` VTable:** 48 slots (`[0..47]`, `0x180` bytes; secondary interface vtable starts at `[48]`). Slot `1` (`+0x08`) = `dtor`, slot `10` (`+0x50`) = `GetRootElement` (`0x293B90`), slot `14` (`+0x70`) = shared `GameHudScreenBase::Update(screen, float dt)` (`0x443110`).
- **HUD Template Tree (`ui_templates.erp`):** All active `game_hud_screen_*.uitemplate` layouts share root `NullElement` `visibility_control` (`1920×1080`, `left/top`, default `pivot=(0.5,0.5)` at `(960,540)`), with left/right widgets grouped in anonymous `500×1080` column `NullElement`s (`x=112..612` and `x=1308..1808`). `dll/hud/hud_motion.cpp` animates `visibility_control` as one unified plane and sets `cmui_kernel`'s native `ignoreParentLayoutAndTransform` byte (`[elem + 0x158] = 1`) on `vehicle_icons_section`, `blocked_controls`, and `ftue_prompt`. `dll/hud/hud_layout.cpp` repositions and scales 13 HUD slots inside `visibility_control` (12 repositionable slots with anchor-matched `hAlign`/`vAlign` and anchor-matched pivots, plus scale-only `Proximity`, never setting `+0x158 = 1`), preserving full HUD Motion synchronization; `Flashback Counter` targets `parent(flashbacks_remaining)` inside `flashback_info` so the rewind timeline bar and full-screen flash stay untouched, `Drift Score` (`drift_combo`) promotes to `1920×1080` with child sync, and `Teammate Info` supports *Below D-pad Controls*, *Under Race Positions*, *Floating*, and *Off* modes.
- **UIElement Thread Safety & Distortion-Free Constraint:** `UIElement::Render` (`0x8C9D60`), `UpdateTransform` (`0x8D8E40`), and `RecalculateTransform` (`0x8D95B0`) lock `[elem + 0x2A0]` via `0x906640` (`EnterCriticalSection`) / `0x906950` (`LeaveCriticalSection`). `perspective = 1` (`0x900825`, unused by all 850 game templates) injects a projective matrix with `z_ndc ≈ 0.9992` causing random D3D12 depth/glyph-cull (`0x8CE340`) dropouts, and `skewX/Y` (`+0x1A0/+0x1A4`, `0x9003B2`) has no 16:9 aspect compensation and visibly distorts text/circles. Updating ONLY translation (`margins`) and uniform `scaleX = scaleY` around `pivot=(0.5, 0.5)` on `visibility_control` keeps every vertex strictly at `z = 0, w = 1` with zero distortion.
- **Camera Pose Source:** Active `NeCamera` (`[[exe + 0x24051B0] + 0xE0]`) holds the final post-modifier world position `float4` at **`+0x140`** and unit orientation quaternion `float4 (qx, qy, qz, qw)` at **`+0x150`** (written in `NeCamera::UpdateFrame` `0xCD7F25..0xCD7F54` from `0xCB313E`/`0xCB31D6`; row-major basis: Row 0 = Right, Row 1 = Up, Row 2 = Forward/Back).
- **`OptionsGameplayScreen` Tab Table (`0x1A1ACF8`, `0x4750E7..0x475278`) & Apply Prompt:** Tab `0` = `lng_options_gameplay`, Tab `1` = `lng_options_difficulty`, **Tab `2` = `lng_options_osd`** (always present in frontend and in-race pause menus; vanilla master `"Full"` combo at `[screen + 0x978]`, individual OSD bool toggles at `[screen + 0x980..0x9D8]`), Tab `3` = `lng_options_online` (frontend only). Hover info panel elements stored at `[screen + 0x8A0]` (`options_info_panel`) and `[screen + 0x8A8]` (`info_label`, `TextElement::vtable[7]` `SetText`). Vanilla bottom-bar **Apply** prompt widget lives at **`[screen + 0x1140]`**, toggled via `0x8DEDF0(applyPrompt, visible)` based on `HasUnsavedChanges` (`0x472180`).
- **`HudMinimapControl` (`0x39FEB0` ctor, 25-slot primary vtable `0x14C6F60`, slot 14 `Update` `0x3A2CD0` → `0x3A35C0`):** Found via `Control::m_children` (`[ctrl + 0x140..+0x148]`, walked in `0x8E5860`). Verified fields: `+0x128` (`uint8_t m_isVisible`), `+0x130` (`UIElement* m_minimapRoot`), `+0x138` (`RectElement* m_minimapMask`), `+0x140` (`UIElement* m_driverIconsElem`, cached at `0x3A0263`), `+0x148..+0x1F0` (`player_icon_%02d[22]`), `+0x1F8` (`start_line`), `+0x200` (`finish_line`), `+0x208..+0x250` (`split_line_%02d[10]`), `+0x258..+0x260` (`boost_zone[2]`), `+0x278` (`int32_t m_mode`, `0`=race, `1`=spectate), **`+0x2E8` (`float m_radius`, meters, vanilla `300.0f` set in `0x443BB9`)**, **`+0x2F0` (`float m_iconFadeStart`, vanilla `0.69f` set in `0x443C64`)**, `+0x2F4` (`uint8_t m_enableIconFade`), `+0x314` (`float m_texelSize[2]`), `+0x320` (`uint8_t m_needsInit`), `+0x324` (`int32_t m_playerIdx`), `+0x328` (`uint32_t m_splitCount`), `+0x330..+0x4F0` (start/finish/split/boost world pos4 + angle + `+0x4F0` hasBoostZones), `+0x5B0`/`+0x5B8` (data context + race handle), `+0x5D8` (`NeCMUITexture* m_miniMapTexture`, bound to `eaid://ego_package/miniMap.rtv` at `0x3A026F..0x3A0285`). `0x3A33F0` only updates `width`/`height` on texture swap and never touches `scaleX`/`scaleY` (`+0x170`/`+0x174`). `EntrantListHandle` passed to `0x5642C0`/`0x564410`/`0x5645B0` is `0x20` bytes with validity/resolved flag `b3` at `+0x18` (verified in `0x3A35FF`, `0x3A2D66`, `0x56443E`, `0x5645CE`). `dll/hud/minimap_behavior.cpp` clones `0x14C6F60` and hooks slot 14 (`Update`) Denuvo-safely to support `Default`, `Circle Expanded`, `Square`, `Full View (Gran Turismo)`, and `Auto Rotate` Off/On.
- **`RectElement` GPU Texture Chain (`dll/hud/minimap_circle.cpp`):** `RectElement::GetTexture(rect, paramName)` = `0x008F62C0` returns `NeCMUITexture*` (vtable `0x141838D38`, populated in `0xD59A80`). `[cmuiTex + 0x20]` = `D3D12Texture*` (for `NeImageResource`), or `[cmuiTex + 0x28]` = `NeGfx2ShaderResourceView*` → `[srvView + 0x60]` = `D3D12Texture*` (verified live for UI `.tga` SRVs; legacy `+0x30` fallback from `0xD5E6E5`, whereas UI `.tga` SRVs store `0xFFFFFFFFFFFFFFFF` at `+0x30`). `D3D12Texture` stores `width` (`+0x28`), `height` (`+0x2C`), and the GPU **`ID3D12Resource*` at `+0xD8`** (`0x95845D`, `0x958A34`, `0x958B36`). Used by `EnsureMinimapTextureStyle` to batch-upload BC7 Mode 6 circle or square masks into `minimap_mask.tga` (`.r` channel) and `minimap.tga` (`.a` channel) via a one-shot `DIRECT` command list on `Proxy_D3D12CreateDevice`'s `ID3D12Device*`, capturing vanilla bytes via `D3D12_HEAP_TYPE_READBACK` before first overwrite so switching back to `Default` restores pixel-exact vanilla textures.
- **`HorizontalStackLayout` (`UIElement + 0x160` `m_childLayout`, vtable `0x01557628`, `Measure` `0x8F2C40`, `Arrange` `0x8FF650`):** Stores `float m_spacing` at `+0x08` and `uint8_t m_inverted` (`0` = L→R, `1` = R→L) at `+0x0C`; `UIElement::GetDesiredSize` (`0x8CFFA0`) reads `float4` from `+0x2F0` (with `m_visible` / `m_effectiveVisible` at `+0x268` / `+0x269`). Used by `dll/hud/hud_element_align.cpp` to natively mirror horizontal stacks without mutating child vectors where possible.
- **`NeCMUIRenderer` / `NeCMUIGenerator` / `cmui.nefx2` HUD Curve Pipeline (`dll/hud/hud_curve.cpp`):** `NullElement` (`0x1556FF8`, 7 slots `[0..6]`, `[1]` dtor `0x8C3550`, `[4]` `Render` `0x8C9CA0`) receives `NeCMUIRenderer*` (`0x1839488` / `0x1839560` / `0x1839850`, 26 slots `[0..25]`: `[1]` `Flush` `0xD61200`, `[16]` `Clear` `0xD40D80`, `[17..19]` `Submit` `0xD40D10`). `Submit*` collects `RtRenderable*` (`*(renderable + 0x18)`, `0x30` bytes: `+0x08` `m_shader`, `+0x10` `m_shaderVersion`, `+0x18` `m_paramData`, `+0x20` `uint16_t m_quadCount`, `+0x28` `m_textures`) when inside `visibility_control` (excluding detached world-space overlays). `Flush` resolves `proxy = [renderer + 0x20]` (`active` `+0x2D`) → `gen = [proxy + 0x20]` (`NeCMUIGenerator`, vtable `0x18396E8`, 8 slots: `[1]` dtor `0xD3EB50`, `[2]` `Generate` `0xD5E780`) and publishes the tagged HUD `RtRenderable*` set indexed by `[gen + 0x44] & 1` (`writeIdx`), with a post-`Flush` pass capturing freshly resolved `*(renderableSec + 0x10)`. On the render thread, `Generate` (`0xD5E780` → `0xD5ED50` → `0xD5EB80`) reads `[gen + 0x30]` (`float4` viewport width/height), `[gen + 0x40] & 1` (`readIdx`), `sortKeysVec = [gen + readIdx*8 + 0x48]`, `rtVec = [gen + readIdx*8 + 0x58]` (`begin` `+0x08`, `end` `+0x10`), and packs StructuredBuffers `T0` (`inBatchElementIndices`), `T1` (`inUIBatchElements`, stride `[shader + 0x16A]`, `row_major float4x4 transform` at `+0`, `maskPlanes[4]` at `+84` or `+88` when `alphaTestThreshold` param != `-1`, `float4 shadowOffset` at `maskPlanesOff + 84` = `+168`/`+172` when `shadowOffset` param != `-1` on `alpha_blending_shadow`), and `T2` (`inUIVertexElements`, stride `[shader + 0x16E]` in `{48, 52, 72, 80, 96}`) in 128-quad batches. Zeroing row 2 of `transform` keeps `z_clip = 0` to avoid `0x8CE340` depth/glyph dropouts, clearing subdivided-axis `shadowOffset` prevents `alpha_blending_shadow` strip overlap/UV truncation on wide message banners, and AABB component clustering in `Angled` keeps icon/title/subtext aligned with their container background.

### Writable `.srdata` Hook Slots (All 11 HUD Screen Factories)
All 11 share `move = 0x26B270`, `destroy = 0x26B4D0`, `copy = nullptr`:

| Screen Template | VTable RVA | Init Guard RVA | Orig Invoke RVA |
|---|---|---|---|
| `game_hud_screen_dlc3` | `0x1A63DA0` | `0x1A63DC0` | `0x26B370` |
| `game_hud_screen_race` (primary) | `0x1A63DC8` | `0x1A63DE8` | `0x26B5B0` |
| `game_hud_screen_time_attack` | `0x1A63DF0` | `0x1A63E10` | `0x26B930` |
| `game_hud_screen_time_trial` | `0x1A63E18` | `0x1A63E38` | `0x26B500` |
| `game_hud_screen_drift` | `0x1A63E40` | `0x1A63E60` | `0x26B870` |
| `game_hud_screen_race` (variant) | `0x1A63E68` | `0x1A63E88` | `0x26B7C0` |
| `game_hud_screen_cross_discipline` | `0x1A63E90` | `0x1A63EB0` | `0x26B710` |
| `game_hud_screen_elimination` | `0x1A63EB8` | `0x1A63ED8` | `0x26B660` |
| `game_hud_screen_demolition_derby` | `0x1A63EE0` | `0x1A63F00` | `0x26B2C0` |
| `game_hud_screen_endurance_new` | `0x1A63F08` | `0x1A63F28` | `0x26B420` |
| `game_hud_screen_test_drive` | `0x1A8F9E0` | `0x1A8FA00` | `0x677AE0` |

---

## Sponsor & Objective Systems (`dll/fixes/sponsor_progress_fix.cpp`)
- **Global App & ServiceRegistry Pointer Chain (`.srdata` `0x01A57298` via `0x00086C90`, live-verified):**
  - `appRoot = [exe + 0x01A57298]` → `gameServices = [appRoot + 0x98]` (vtable `0x014F5C08`).
  - `ObjectiveSystem*` is directly at `[gameServices + 0x1A8]` (`0x6816BE`) and both `PlayerSponsorSystem*` and `ObjectiveSystem*` are registered in `serviceReg = *([gameServices + 0x68])` (`std::unordered_map` list sentinel at `[serviceReg + 0x48]`, node `+0x00` next, `+0x18` service ptr; `ServiceRegistry::Find` = `0xD7CC90`).
- **`PlayerSponsorSystem`** (primary vtable `0x014B4EF0`, `ISaveData` at `+0x18` vtable `0x014B5048` [15 slots `[0..14]`: `[2]` `Load` `0x300A00`, `[3]` `PostLoad` `0x301D70`, `[5]` `CheckEntitlementRevoked` `0x3018F0`, `[6]` `HandleEntitlementRevoked` `0x301D40`]):
  - `+0xA8`: `ObjectiveSystem*`
  - `+0xC8`: `LocalPlayer*` (`uint16_t playerId` at `+0x1C0`)
  - `+0x500`: `uint32_t m_activeSponsorId`
  - Helpers: `FindSponsor(this, id)` = `0x00301230` (returns sponsor with `uint32_t* objIds` at `+0x80`, `int32_t count` at `+0x90`), `SetSponsorObjectivesActive(this, id, &playerId, bool)` = `0x00301E90`.
- **`ObjectiveSystem`** (primary vtable `0x014B3AE0`, `ISaveData` at `+0x18` vtable `0x014B3C38` [15 slots `[0..14]`: `[2]` `Load` `0x2E5DB0`, `[3]` `PostLoad` `0x2E8100`, `[5]` `CheckEntitlementRevoked` `0x2E6D20`, `[6]` `HandleEntitlementRevoked` `0x2E7DC0`]):
  - `+0x250` / `+0x260`: `PlayerObjectivesEntry` array (stride `0x70B0`; `+0x10`/`+0x20` = `{ uint32_t id; ObjectiveBase* obj; }` array, stride `0x10`).
  - `OnEventPlayer` = `0x002E8C40` (guards states `{2, 3, 4}` at `0x002E8E94`, leaving `m_state == 1` exposed before post-race `CommitCompleted` `0x002E6E40`).
- **`SponsorObjective`** (`ObjectiveBase` → `ManuallyActivatedObjective` → `SponsorObjective`, vtable `0x014B3ED8` [13 slots: `[0]` dtor, `[5]` `CheckEntitlementRevoked`, `[6]` `HandleEntitlementRevoked` `0x002D6BA0`, `[9]` `OnEvent` `0x002EC0C0`]):
  - `+0x18` `uint32_t id`, `+0x1C` `uint8_t m_state`, `+0x20` `uint8_t m_bEntitlementHandled`, `+0x50` `uint64_t m_resetEventsMask`, `+0xC0`/`+0xD0` components array, `+0x1E0` `uint8_t m_bIsActive` (unserialized).
- **Component VTables (28 slots `[0..27]`):** `RepeatComponent` (`0x014B1B40`, `+0xD8` `GetTotalProgress`), `HitTotalRequirement` (`0x014AF7A8`, `+0x98` `CalcBaseline`). Component offsets: `+0x18` `m_selfProgress`, `+0x24` `m_totalProgress`, `+0x30`/`+0x40` children.

### Writable `.srdata` Sponsor-Switch Slots (`SponsorProgressFix`)
| Hook Purpose | VTable RVA | Init Guard RVA | Orig Invoke RVA | Orig Copy / Move / Destroy RVAs |
|---|---|---|---|---|
| `PlayerSponsorsScreen` Select button (`capture[0]` = `PlayerSponsorsScreen*` → `0x4B2790`) | `0x1A78B70` | `0x1A78B90` | `0x4B1220` | `0x1D9970` / `0x1D9970` / `0x07D8B0` |
| `PlayerSponsorsScreen` Sponsor tile click (`[capture[0]+0x18]` = `PlayerSponsorsScreen*` → `0x4B2790`) | `0x1A78C10` | `0x1A78C30` | `0x4B11B0` | `0x1D9970` / `0x1D9970` / `0x07D8B0` |
- **`PlayerSponsorsScreen` Offsets:** `+0x328` `uint32_t activeSponsorId`, `+0x330` `selectedSponsorKey` (25-byte POD `[0x00..0x13] + [0x18]`), `+0x350` `activeSponsorKey`, `+0x390` `flags` (bit `0` commits `SetActiveSponsor` `0x300720` in `0x4B1E50`).

---

## System Events & Unfocused Auto-Pause (`dll/fixes/unfocused_pause.cpp`)
- **System Event Manager Pointer Chain (`.srdata` `0x01A57298`):**
  - `appRoot = [exe + 0x01A57298]` → `app = [appRoot + 0x70]` (or `[[appRoot + 0x98] + 0x78]`) → `win = [app + 0x098]` (`[win + 0x2B3]` = `uint8_t isFocused`, cleared on `WM_KILLFOCUS` at `0x0098C8A3` / set on `WM_SETFOCUS` at `0x0098C86D`, focus callback `[win + 0x350]` = `0x00CCAA70` with `[win + 0x358]` = `neApp*`) and `sysEventMgr = [app + 0x0A0]` (`ThreadSafeEventManager` vtable `0x0155F8F0`, 9 slots `[0..8]`; base `EventManager` vtable `0x0155F8A8`).
  - Virtual slots: `[0]` `dtor`, `[4]` `RegisterListener(self, uint32_t eventId, const SysEventCallback* cb)` (`0x0094A7B0`), `[5]` `UnregisterListener(self, uint32_t eventId, const SysEventCallback* cb)` (`0x0094BA00`), `[6]` `PostEvent(self, void* ev, uint32_t queued)` (`0x0094B720`), where `SysEventCallback` is `{ void* fn; void* userData; }`.
  - Listener map at `[sysEventMgr + 0x060]` (list sentinel: `+0x08` next, `+0x10` `uint32_t eventId`, `+0x18` `ListenerVec*` with `+0x10` begin / `+0x18` end), guarded on `ThreadSafeEventManager` by `CRITICAL_SECTION` at `[sysEventMgr + 0x110]`.
- **Focus-Lost Auto-Pause Flow (Event `11` + Fallback Events `4`, `7`, and `8`):**
  - On PC Alt-Tab, `WM_KILLFOCUS` / `WM_SETFOCUS` calls `[win + 0x350]([win + 0x358], dl)` (`0x00CCAA70`), which posts **System Event `11` (`0x0B`)** (`ev + 0x10` = `uint8_t isFocused`, `0` lost / `1` gained, confirmed via Event `11` serializer `0x00CD96F0` and live queue buffer). `sysEventMgr` dispatches Event `11` to `InputSystem::OnEvent11` (`0x00D4FEB0`, left untouched so unfocused keyboard/mouse input remains ignored) and `GameServices::OnEvent11` (`0x0056DD90`, Denuvo VM'd, pre-registered at `0x00570422`), which triggers the pause (`'SessionPauseRequest'` on `gameBus` `*([exe + 0x023FBB90] + 8)` → `RaceFlow::OnSessionPauseRequest` `0x0066D510` → `SessionPauseSystem::SetPendingPause` `0x0033CDE0` setting `[pauseSys + 0xA5] = 1`) and audio suspend (`[AudioMod + 0x158] = 1`).
  - `RaceFlow` (`0x0066AA60`) also registers Event `4` (`0x0066BBF0`, `FocusLost`) and Event `7` (`0x0066BBC0`, overlay/focus) calling `SessionPauseSystem::SetPendingPause` (`0x0033CDE0`), and `GameServices` (`0x00570344`) pre-registers Event `7` (`0x0056D9D0`, posts `0x13` to `InterruptQueue` → `0x00685738` → `0x00575610` → `SessionPauseRequest(0)` alongside `0x00A565D0`, `GameAudioModule` suspend `+0x180`, and `NeRenderSettingsProxy`) and Event `8` (`0x0056DD30`, posts `SessionPauseRequest(0)` when `flags(+0x4BC) & 0x08` is set).
  - Wrapping `GameServices::OnEvent11` (`0x0056DD90`) alongside fallback Events `4`, `7`, and `8` in both `RegisterListener`/`UnregisterListener` and `[sysEventMgr + 0x060]` (suppressing paired Event `11` focus-lost/gained transitions to keep internal state balanced, and gating Event `7` pause paths on `![win + 0x2B3]`) blocks Windows Alt-Tab auto-pause while preserving overlay pause (`[win + 0x2B3] != 0`) and unfocused input ignoring.

---

## Vehicle Collision Assistance (`dll/fixes/vehicle_collision_fix.cpp`)
- **`GameVehicleCollisionHandler` & Contact Pre-Processor (`.udata` / `.rdata` / `.srdata`):**
  - `0x00532420` loads 26 `collision_assistance.*` config keys from `GameValueDatabase` (`0x00E10EC0` → `0x00E0CEF0` / `0x00E0CF90`) into a **writable `0x5C`-byte `.srdata` struct at `0x01A7BE00..0x01A7BE5B`**.
  - Writable `.srdata` contact dispatch tables: `0x01A7BDD0` (2× fn*, indexed by `0x00531C20`, pointing to `0x005310C0`) and `0x01A7BDE0` (2× fn*, indexed by `0x00531C10`, pointing to `0x00531000`).
  - `0x005310C0` dispatches car-vs-car (`CARW`/`CARB`) contacts to `0x00531C60`, which in normal races sets frictionless bit `1` (`0x02`) on `[contact + 0xC1]` when `vehVsVehFrictionless != 0`, replaces `[contact + 0xB0]` with the CoM-midpoint normal, and projects out `upDir` when `enableUpDirResolve != 0`; in `DemolitionDerby`, it branches on `IsAI` (`0x007A2800` → `0x007C71D0`, `[ctrl + 0x54F] != 7`) to write `10.0` (AI) vs `1.0` (Human) into `[contact + 0x70..+0x7C]` (`0x00C72090`).
  - `GameVehicleCollisionHandler` vtable `0x014F18E8` main slots (`0x00533B90`, `0x00533070`, `0x005338C0`, `0x00533D50`, `0x00534440`, `0x005344C0`) are Denuvo-VM-protected.
- **`.srdata` `CollisionAssistanceParams` Layout (`0x01A7BE00`, `0x5C` bytes, live snapshot defaults):**
  - `+0x00` `uint8_t enableComInterp` (`1`), `+0x01` `enableUpDirResolve` (`1`), `+0x02` `enableAiVsAi` (`0`), `+0x03` `vehVsVehFrictionless` (`1`)
  - `+0x04..+0x10` `float`: `comInterpAIMin` (`0.1`), `comInterpAIMax` (`0.2`), `comInterpHumanMin` (`0.5`), `comInterpHumanMax` (`0.775`)
  - `+0x14..+0x1C` `float`: `upDirInterp` (`1.0`), `absTriggerSpeed` (`5.0`), `relTriggerSpeed` (`15.0`)
  - `+0x20..+0x2C` `float`: `minMassScale` (`1.125`), `maxMassScale` (`1.5`), `minInertiaScale` (`1.125`), `maxInertiaScale` (`1.5`)
  - `+0x30..+0x4C` `float`: `minAngle` (`0.0`), `maxAngle` (`70.0`), `minDistance` (`0.5`), `maxDistance` (`4.5`), `minVelocityToContactDelta` (`0.2`), `wheelToWheelFriction` (`-1.0`), `wheelToWheelMultiple` (`0.0`), `wheelToWheelMaxImpulse` (`0.0`)
  - `+0x50` `float aiBiasingPercentage` (`0.05`), `+0x54` `uint8_t enableDullAngularEffect` (`1`), `+0x58` `float maxInertiaScaleDullAngularEffect` (`500.0`)
- **`Contact`, `RigidBody`, and Physics `Solver` Structures (`Phase 2`):**
  - `0x01A7BDB0` holds the last deduplicated `Contact*` written by `0x005310C0`.
  - `Contact` (vtable `0x018289B8`, stride `0xD0`): `+0x18` `rbA`, `+0x20` `rbB`, `+0x28` `Contact* next`, `+0x44` `uint8_t isStaticB`, `+0x46` `uint8_t solverFlags` (bit `0`=`0x01` skip, bit `1`=`0x02` active), `+0x48` `geomA`, `+0x50` `geomB`, `+0x58` `uint32_t* matA` / `+0x60` `matB` (`'CARW'`/`'CARB'`), `+0x68` `float penetration`, `+0x70..+0x7C` `float scales[4]` (`invMassScaleA`, `invMassScaleB`, `invInertiaScaleA`, `invInertiaScaleB` copied into solver rows in `0x00C76C51..0x00C76C6F` and multiplied into $M^{-1}$ in `0x00C44980..0x00C44A15`), `+0x90` `float ptA[4]` (world contact point), `+0xB0` `float normal[4]`, `+0xC0` `uint8_t immovableMode` (`0`=normal, `1`=body B infinite mass, `2`=body A infinite mass via `0x00C76C38`/`0x00C76D0E`), `+0xC1` `uint8_t contactFlags` (bit `1`=`0x02` frictionless, bit `3`=`0x08` interpenetration resolved).
  - `RigidBody` (`geom + 0x140`): `+0x100` world `invInertiaTensor` (`+0x114` yaw diagonal), `+0x1B0` `float comPos[4]`, `+0x340` `float angVel[4]`, `+0x360` `float linVel[4]`, `+0x478` `geom`, `+0x480` `worldSub`, `+0x52C` `float mass`, `+0x530` `float invMass`. `worldSub`: `+0x10` `uint32_t solverCount`, `+0x28` `Solver** solverArray` (workers sharing vtable `0x01828580`, 32 slots `[0..31]`).
  - `Solver::Solve` (`0x01828580` slot `[7]` = `0x00C7A200` → `0x00C7A210`): `int(void* solver, void* island, float dt)`; `*(Contact**)(island + 0x00)` starts the contact list linked via `+0x28`. Live Phase 2b telemetry proved `Solver::Solve` itself is 100% Newtonian (`dpA == dpB`, `anomScales = 0`).
  - **Car Role & Service Lookup:** `geom + 0xF0` → `[+0x10]` `Entity*` (`+0x28` `compArr`, `+0x30` `compCount`); `GridVehicleComponent` (vtable `0x014F22D0`) has `GameVehicle*` at `+0xC8`, with `GameVehicle + 0x98` = `uint32_t vehicleId` (`0..11`) and `GameVehicle + 0xA0` = `uint8_t isAI` (`0` = Human, `1` = AI). `CollisionHelperService+0x18` (vtable `0x014F13C0`, singleton at `0x0242C3C0`) exposes dispatch accessors `[1]` `0x00531C20`, `[2]` `0x00531C10`, and VM slot `[3]` `0x00531C40`.
- **AI Anti-Slide Grip Boost, Obfuscated Wheel Grip/Power Multipliers & `AIConfigManager` (`Phase 3`):**
  - **AI Anti-Slide Lateral Grip Boost (`0x0011B700`, called from `0x0011AD6D`):** Per-frame AI physics pass checks slip error (`|[ai + 0x2C50]| > 0.001`) and boosts all 4 AI tyres' lateral grip via `0x00EAD950` (`0x007AB520`) using `.srdata` floats **`0x01A0B374`** (`0.10f` outward, read at `0x0011B958`) and **`0x01A0B378`** (`0.05f` inward, read at `0x0011B962`), ramp `0x01A0B37C` (`4.0f`). Base/rubberband power (`powerModifier = 1.04`, catchup up to `1.15x`) is written via `0x007A1FB0`. `Human#0` is reset to `1.0f` every frame (`0x0011B87E`).
  - **Obfuscated Per-Wheel Grip & Power Setters (multiplicative inverse encoding):** `0x007AB520` stores `[wheel + 0x228]` `latGrip * 0x2CFCB7C1`, `0x007AB540` stores `[wheel + 0x224]` `longGrip * 0x5180BC41`, and `0x007A1FB0` stores `[[veh + 0x08] + 0x42E0]` `power * 0x77312443` (consumed in `VehiclePhysics::SolveWheelForces` at `0x007BEA28` on `isAI != 0` via `* 0x6801486B`, boosting both lateral and longitudinal tyre forces by `clamp((|speed_42C8|-1)/9,0,1)*(mult-1)`).
  - **Superhuman AI Yaw-Assist Torque & Steering Clamp (`0x007B85B7..0x007B875B`, `0x007BE2A0..0x007BE850`, `.srdata` `0x01A9D8D4`):** Every vehicle runs Yaw-Assist (`p8 + 0x3068`, applying `chassis.torque` `[rbx + 0x50]` from `tan(p8->steer_4194 * (1 - understeer)) * speed / wheelbase` at `0x007BE515..0x007BE808`). On Human (`p8 + 0x26D4 == 1`), `p8 + 0x4194` is speed-clamped (`0x007B0970`) and slew-rate limited (`0x007AF0C0`); on AI (`p8 + 0x26D4 == 0`), `p8 + 0x4194` bypasses both clamps (`±30°` instant snap vs `±6.1°` at 180 km/h) while `p8 + 0x4198` drives visual/Ackermann wheels. **Important:** holding `p8 + 0x26D4 = 1` globally on unhit AI cars adds ~250 ms slew-rate phase lag to AI's closed-loop steering PID and causes tank-slapper crashes in normal corners, so `Hook C` scopes `p8 + 0x26D4 = 1` strictly per impacted AI car during a post-collision recovery window (`2 * AiCollisionReactionDelayMs`, `500 ms` default). (`0x007B7B1E` is `isAI == 0`-guarded.) AI `p8 + 0x417C` is reset every frame by `0x00E731F4`; `.srdata` **`0x01A9D8D4`** (`300.0f`, read at `0x007B1A18`/`0x007B1A63`) sets AI LOD2 rate (`300 -> 960 Hz`). Driving assists (`VehicleHandlingSettings` `ABS`/`ATC`/`StabilityControl`) are identical between player and AI.
  - **Per-Frame Service Update VTables (43 slots `[0..42]`, no `-8` COL):** `GameModule + 0x160` holds `VehicleControlService` (vtable `0x0151A6D0`), whose slot `[37]` `Update` (`0x0075E080` → `0x0075E1A0` → `0x0075E65D`) writes `[[gv + 0x130] + 0x2C]` (`p8 + 0x26D4`) on every AI vehicle each frame. `GameModule + 0x280` holds `AIService` (vtable `0x0148A668`), whose slot `[39]` `Update` (`0x0011AD30` → `0x0011B700` → `0x0011BB0D`) writes `p8 + 0x42E0` (`1.0f = 0x9E800000`) each frame.
  - **`AIConfigManager` Static Chain & `AIConfig` (`0x0150DDA0`):** `[exe + 0x01A92A90]` → `+0x20` `GameServices` (`0x014A87A0`) → `+0x100` `GameModule` (`0x014F5C08`) → `+0x280` `AIService` (`0x0148A668`) → `+0x48` → `+0x10` `AIWorld` → `+0x40` `AIConfigManager` → `+0x1C8` `std::map` RB-tree sentinel (`+0x08` root; node `+0x00` left, `+0x10` right, `+0x19` `uint8_t isNil`, `+0xB8` `AIConfig*`). Each `AIConfig` has `const char* name` at `+0x7570` and `0x2ED` `AIConfigParam` entries at `+0x18` (stride `0x28`, vtable `0x0150AC50`, `+0x08` `uint32_t type` `1=float`/`3=bool`, `+0x18` value — **low single `uint8_t` only** for bools); key indices: `[24]` `tgOffsetPowerMultiplier`, `[31]` `asPushChance`, `[35]` `asBargeEnabled`, `[127]` `ovOffsetMergeFactorForCollision`, `[223]` `tkChance`, `[293]` `coBrakeForAlongsidePlayer`, `[310]` `contactReactAggressively`, `[313]` `contactOffsetMergeFactor`, `[314]` `contactWithPlayerOffsetMergeFactor`, `[318]` `contactReactToPlayerOnly`, `[364..365]` `powerModifier`/`Wet`, `[366..367]` `enableLateral/LongitudinalGripMultiplier`, `[408]` `aggressionSystemEnabled`, `[468]` `hvBargeAttraction`, `[469]` `hvBargeMergeFactor`, `[476]` `hvAlongsideMergeFactorPlayerMult`, `[483]` `daAggressionSystemEnabled`, `[601]` `stAngVelFactor`, `[603..604]` `stAngleFactorMin`/`Max`, `[607]` `stSlideFactor`, `[614]` `throttleSlideLiftMin`, `[640..641]` `tcMinLevel`/`tcMaxLevel`, `[736..738]` `assistsABS`/`ATC`/`ESP`.
