#pragma once

#include <cstdint>

namespace glmod {

// ============================================================================
// Single Source of Truth for GridLegends.exe RVAs
// Target baseline: GridLegends.exe (PE32+ x64, nominal base 0x140000000,
// file size 438,845,000 bytes, SHA-256 46e0f901...cb53e0b1).
//
// All values are module-relative RVAs added to runtime exeBase at load time.
// Struct member offsets (kOff*) and vtable slot indices remain in each module.
// ============================================================================

inline constexpr uint64_t  kExpectedExeSize               = 438845000ULL;
inline constexpr uintptr_t kExpectedImageBase             = 0x140000000ULL;

// ----------------------------------------------------------------------------
// Core / Generic Helpers (.udata)
// ----------------------------------------------------------------------------
inline constexpr uintptr_t kRvaNoopFn                     = 0x0007D8B0;
inline constexpr uintptr_t kRvaCopyQwordFn                = 0x001D9970;
inline constexpr uintptr_t kRvaCmuiFactoryMoveDefault     = 0x0026B270;
inline constexpr uintptr_t kRvaCmuiFactoryDestroyDefault  = 0x0026B4D0;
inline constexpr uintptr_t kRvaSetEngineString            = 0x00371F40;

// ----------------------------------------------------------------------------
// AudioSystem & Input (.udata / .rdata / .srdata)
// ----------------------------------------------------------------------------
inline constexpr uintptr_t kRvaInputGetWheelUp            = 0x000ACEC0; // int32_t(inputCtx) -> inputMgr->vtable[8]
inline constexpr uintptr_t kRvaInputGetWheelDown          = 0x000AD280; // int32_t(inputCtx) -> inputMgr->vtable[9]
inline constexpr uintptr_t kRvaAudioSystemSetState        = 0x0015D100;
inline constexpr uintptr_t kRvaAudioSystemVTable          = 0x014905C8;
inline constexpr uintptr_t kRvaAudioSystemPtr             = 0x01A15550;
inline constexpr uintptr_t kRvaDefaultAudioObjId          = 0x01B049F4;

// HashedString UI input actions in .rdata ({ uint64_t hash; const char* name; })
inline constexpr uintptr_t kRvaActionBack                 = 0x0147B0B0; // { 0x5bb421a2, "back" }
inline constexpr uintptr_t kRvaActionSelect               = 0x0149AF30; // { 0x11c2662d, "select" }
inline constexpr uintptr_t kRvaActionCursorClick          = 0x01553C70; // { 0xefbd5b88, "cursor_click" }
inline constexpr uintptr_t kRvaActionNavLeft              = 0x01553C90; // { 0xc0355f82, "navigate_left" }
inline constexpr uintptr_t kRvaActionNavRight             = 0x01553CA0; // { 0xf0c586ef, "navigate_right" }
inline constexpr uintptr_t kRvaActionScrollUp             = 0x01553CF8; // { 0x9878770c, "scroll_up" }
inline constexpr uintptr_t kRvaActionScrollDown           = 0x01553D08; // { 0xdbee6a99, "scroll_down" }

// ----------------------------------------------------------------------------
// CMUI / UI Elements, Controls, Templates, Focus & Input (.udata / .rdata / .srdata)
// ----------------------------------------------------------------------------
inline constexpr uintptr_t kRvaGetRootElement             = 0x00293B90;
inline constexpr uintptr_t kRvaSetHoverCallback           = 0x002949A0;
inline constexpr uintptr_t kRvaSetWidgetText              = 0x0035C450;
inline constexpr uintptr_t kRvaComboValueRefreshDisplay   = 0x0035F670;
inline constexpr uintptr_t kRvaSetToggleValue             = 0x00361AA0;
inline constexpr uintptr_t kRvaUiDispatchAnimEvent        = 0x00374200; // UIElement::DispatchEvent(root + 0x70, eventName, &animCtx)
inline constexpr uintptr_t kRvaComboIndexSetIndex         = 0x003C0C70; // ComboIndexControl::SetIndex(widget, int32_t idx)
inline constexpr uintptr_t kRvaConstructSlider            = 0x003F4BC0;
inline constexpr uintptr_t kRvaSetSliderValue             = 0x003F6980; // void(void* slider, float val)
inline constexpr uintptr_t kRvaSetSliderCallback          = 0x003F69F0;
inline constexpr uintptr_t kRvaCreateButtonWidget         = 0x0040FA40;
inline constexpr uintptr_t kRvaMenuHoverAnim              = 0x00424240; // plays 'play_hover_on' on screen root (focusState == 0)
inline constexpr uintptr_t kRvaCreateComboValueU8         = 0x0043F2F0; // CreateComboValueControl<uint8_t>(panel, elemPath, &vec)
inline constexpr uintptr_t kRvaOrigSmartWrapDestroy       = 0x004DE7E0;
inline constexpr uintptr_t kRvaOrigSmartUpWrapInvoke      = 0x004DE820;
inline constexpr uintptr_t kRvaOrigSmartDownWrapInvoke    = 0x004DE830;
inline constexpr uintptr_t kRvaOrigSmartWrapCopy          = 0x004DE840;
inline constexpr uintptr_t kRvaOrigBoolToggleMove         = 0x004DE7C0;
inline constexpr uintptr_t kRvaOrigBoolToggleDestroy      = 0x004DE7D0;
inline constexpr uintptr_t kRvaOrigBoolToggleInvoke       = 0x004DE8A0;
inline constexpr uintptr_t kRvaAddSmartScreenWidget       = 0x004DF6B0;
inline constexpr uintptr_t kRvaAddSmartScreenBoolToggle   = 0x004DF800;
inline constexpr uintptr_t kRvaOrigSliderTrackCbInvoke    = 0x008ADF50;
inline constexpr uintptr_t kRvaOrigComboPrevClickInvoke   = 0x008ADFF0; // -> 0x8C2C90
inline constexpr uintptr_t kRvaOrigComboNextClickInvoke   = 0x008AE350; // -> 0x8C2E00
inline constexpr uintptr_t kRvaDestroyTemplateBuilder    = 0x008C1850;
inline constexpr uintptr_t kRvaAttachChildElement         = 0x008C9800;
inline constexpr uintptr_t kRvaAttachWidget               = 0x008C9A90;
inline constexpr uintptr_t kRvaFindChildById              = 0x008CE900; // UIElement::FindChildById(parent, id)
inline constexpr uintptr_t kRvaFindElementByPath          = 0x008CE9F0;
inline constexpr uintptr_t kRvaFocusWidget                = 0x008CF110; // FocusManager::SetFocus(focusTarget)
inline constexpr uintptr_t kRvaUiGetHeight                = 0x008D0D00;
inline constexpr uintptr_t kRvaGetLocalizedString         = 0x008D0D90;
inline constexpr uintptr_t kRvaUiIsEnabled                = 0x008D1260; // [elem + 0x26A]
inline constexpr uintptr_t kRvaUiIsVisible                = 0x008D1280; // [elem + 0x268]
inline constexpr uintptr_t kRvaUiGetWidth                 = 0x008D2D70;
inline constexpr uintptr_t kRvaBuildTemplate              = 0x008D3610;
inline constexpr uintptr_t kRvaUiMarkChildVisualDirty     = 0x008D4450; // propagates +0x301 childVisualDirty up parent chain
inline constexpr uintptr_t kRvaMarkTransformDirty         = 0x008D4530;
inline constexpr uintptr_t kRvaUiScreenNormToLocal        = 0x008DCB50; // float*(void* elem, float* outLocalNorm4, const float* cursorNorm4)
inline constexpr uintptr_t kRvaFocusNodeSetOnNavigate     = 0x008DECC0; // FocusNode::SetOnNavigate(focusNode, CmuiFunc*)
inline constexpr uintptr_t kRvaSetPromptVisible           = 0x008DEDF0; // Control::SetVisibleAndEnabled(promptCtrl, uint8_t)
inline constexpr uintptr_t kRvaShaderSetFloat2            = 0x008DEEC0;
inline constexpr uintptr_t kRvaShaderSetFloat             = 0x008DEED0;
inline constexpr uintptr_t kRvaUiSetHeight                = 0x008DF460;
inline constexpr uintptr_t kRvaUiSetEnabled               = 0x008DF5A0;
inline constexpr uintptr_t kRvaUiSetMargin                = 0x008DFB60;
inline constexpr uintptr_t kRvaUiSetOpacity               = 0x008DFE30; // UIElement::SetOpacity(elem, float)
inline constexpr uintptr_t kRvaSetChangedOptionVis        = 0x008E0400; // Control::SetChangedOptionVisible(control, uint8_t)
inline constexpr uintptr_t kRvaScrollbarSetValue          = 0x008E0B50; // Scrollbar::SetValue(sb, float norm, uint8_t notify)
inline constexpr uintptr_t kRvaUiMarkRenderDirty          = 0x008E0CF0;
inline constexpr uintptr_t kRvaUiSetRotationZ             = 0x008E2800; // (UIElement*, float degrees)
inline constexpr uintptr_t kRvaUiSetVisible               = 0x008E3090;
inline constexpr uintptr_t kRvaUiSetWidth                 = 0x008E33D0;
inline constexpr uintptr_t kRvaBaseComboUpdate            = 0x008E4D70;
inline constexpr uintptr_t kRvaButtonControlUpdate        = 0x008E5FF0; // ButtonControl::Update (reads +0x1E4 acceptsCursorClick)
inline constexpr uintptr_t kRvaSliderSyncTrackAndDisplay  = 0x008E8BA0; // void(void* slider)
inline constexpr uintptr_t kRvaInitTemplateBuilder        = 0x008EEFA0;
inline constexpr uintptr_t kRvaInitTemplateRef            = 0x008EF1B0;
inline constexpr uintptr_t kRvaInputGetCursorNorm         = 0x008F5DC0; // float*(inputCtx, float outXY[4]) -> normalized [0..1]
inline constexpr uintptr_t kRvaRectGetTexture             = 0x008F62C0; // RectElement::GetTexture(rect, paramName)
inline constexpr uintptr_t kRvaInputGetActionAxis         = 0x008F63E0; // float(inputCtx, &action, control) -> right-stick scroll axis
inline constexpr uintptr_t kRvaInputCheckActionHeld       = 0x008F7860;
inline constexpr uintptr_t kRvaInputIsFocused             = 0x008F78C0;
inline constexpr uintptr_t kRvaInputIsHovered             = 0x008F7900;
inline constexpr uintptr_t kRvaInputIsActionJustPressed   = 0x008F7A20;
inline constexpr uintptr_t kRvaGetUiAllocator             = 0x008F8250;
inline constexpr uintptr_t kRvaFocusSetFocus              = 0x00901560;
inline constexpr uintptr_t kRvaElemLockCS                 = 0x00906640; // EnterCriticalSection([elem + 0x2A0])
inline constexpr uintptr_t kRvaElemUnlockCS               = 0x00906950; // LeaveCriticalSection([elem + 0x2A0])

inline constexpr uintptr_t kRvaComboIndexControlVTable    = 0x014BF3C0; // ComboIndexControl<uint32_t> primary vtable
inline constexpr uintptr_t kRvaRealInputProviderVTable    = 0x014D1AF0; // IUIInputProvider, 17 primary slots [0..16] (rejects modal NullInputProvider 0x1554130)
inline constexpr uintptr_t kRvaFloatSliderVTable          = 0x014D2038; // SliderExtendedControl<float>, 22 primary slots
inline constexpr uintptr_t kRvaUintSliderVTable           = 0x014E2A58; // SliderExtendedControl<uint32_t>, 22 primary slots
inline constexpr uintptr_t kRvaVtableTextElement2         = 0x01554390;
inline constexpr uintptr_t kRvaSliderTrackVTable          = 0x01555600; // SliderTrackBar, 21 primary slots
inline constexpr uintptr_t kRvaVtableTextElement1         = 0x01557030;
inline constexpr uintptr_t kRvaRectElementVTable          = 0x015570F8;
inline constexpr uintptr_t kRvaVtableHorizStackLayout     = 0x01557628;

inline constexpr uintptr_t kRvaSrEmptyCmuiFuncVTable     = 0x01A0F318; // Default empty CmuiFunc vtable used by anim dispatch
inline constexpr uintptr_t kRvaEmptyUintOnChangeVTable    = 0x01A105E0;
inline constexpr uintptr_t kRvaEmptyFloatFormatterVTable  = 0x01A18140;
inline constexpr uintptr_t kRvaEmptyUintFormatterVTable   = 0x01A1B3C8;

inline constexpr uintptr_t kRvaSrSmartUpWrapVTable        = 0x01A79EF8;
inline constexpr uintptr_t kRvaSrSmartUpWrapGuard         = 0x01A79F18;
inline constexpr uintptr_t kRvaSrSmartDownWrapVTable      = 0x01A79F20;
inline constexpr uintptr_t kRvaSrSmartDownWrapGuard       = 0x01A79F40;
inline constexpr uintptr_t kRvaSrBoolToggleFactoryVTable  = 0x01A79F48;
inline constexpr uintptr_t kRvaSrBoolToggleFactoryGuard   = 0x01A79F68;
inline constexpr uintptr_t kRvaSrSliderTrackCbVTable      = 0x01B03F28;
inline constexpr uintptr_t kRvaSrSliderTrackCbGuard       = 0x01B03F48;
inline constexpr uintptr_t kRvaSrComboPrevClickVTable     = 0x01B044F0;
inline constexpr uintptr_t kRvaSrComboPrevClickGuard      = 0x01B04510;
inline constexpr uintptr_t kRvaSrComboNextClickVTable     = 0x01B04518;
inline constexpr uintptr_t kRvaSrComboNextClickGuard      = 0x01B04538;

// ----------------------------------------------------------------------------
// Camera & Gameplay Global (.rdata / .srdata)
// ----------------------------------------------------------------------------
inline constexpr uintptr_t kRvaNeCameraVTable             = 0x0182EF58;
inline constexpr uintptr_t kRvaGameplayGlobal             = 0x024051B0;

// ----------------------------------------------------------------------------
// HUD Screens & Minimap (.udata / .rdata / .srdata)
// ----------------------------------------------------------------------------
inline constexpr uintptr_t kRvaQueryFloat                 = 0x0018FA30;
inline constexpr uintptr_t kRvaQueryBool                  = 0x00191440;
inline constexpr uintptr_t kRvaQueryEntrantData           = 0x00352720;
inline constexpr uintptr_t kRvaMinimapUpdateOrig          = 0x003A2CD0;
inline constexpr uintptr_t kRvaMinimapUpdateDrivers       = 0x003A2D10;
inline constexpr uintptr_t kRvaMinimapProjectIcon         = 0x003A3120;
inline constexpr uintptr_t kRvaMinimapUpdateIconTex       = 0x003A33F0;
inline constexpr uintptr_t kRvaMinimapUpdateTrack         = 0x003A3870;
inline constexpr uintptr_t kRvaGetEntrantList             = 0x005642C0;
inline constexpr uintptr_t kRvaGetEntrantHandle           = 0x00564410;
inline constexpr uintptr_t kRvaGetEntrantCount            = 0x005645B0;
inline constexpr uintptr_t kRvaInitDataView               = 0x00993360;
inline constexpr uintptr_t kRvaInitEmptyView              = 0x00993380;

inline constexpr uintptr_t kRvaHudMinimapCtrlVTable       = 0x014C6F60; // HudMinimapControl primary vtable (25 slots, slot 14 = Update)

inline constexpr uintptr_t kRvaKeyMinX                    = 0x01A130F8;
inline constexpr uintptr_t kRvaKeyMinZ                    = 0x01A13138;
inline constexpr uintptr_t kRvaKeyMaxX                    = 0x01A13178;
inline constexpr uintptr_t kRvaKeyMaxZ                    = 0x01A131B8;
inline constexpr uintptr_t kRvaKeyEntrantPose             = 0x01A13378;
inline constexpr uintptr_t kRvaKeySupersample             = 0x01A13718;
inline constexpr uintptr_t kRvaKeyEntrants                = 0x01A18950;

// 11 HUD screen factories in .srdata / .udata
inline constexpr uintptr_t kRvaSrHudDlc3VTable            = 0x01A63DA0;
inline constexpr uintptr_t kRvaSrHudDlc3Guard             = 0x01A63DC0;
inline constexpr uintptr_t kRvaOrigHudDlc3Invoke          = 0x0026B370;
inline constexpr uintptr_t kRvaSrHudRaceVTable            = 0x01A63DC8;
inline constexpr uintptr_t kRvaSrHudRaceGuard             = 0x01A63DE8;
inline constexpr uintptr_t kRvaOrigHudRaceInvoke          = 0x0026B5B0;
inline constexpr uintptr_t kRvaSrHudTimeAttackVTable      = 0x01A63DF0;
inline constexpr uintptr_t kRvaSrHudTimeAttackGuard       = 0x01A63E10;
inline constexpr uintptr_t kRvaOrigHudTimeAttackInvoke    = 0x0026B930;
inline constexpr uintptr_t kRvaSrHudTimeTrialVTable       = 0x01A63E18;
inline constexpr uintptr_t kRvaSrHudTimeTrialGuard        = 0x01A63E38;
inline constexpr uintptr_t kRvaOrigHudTimeTrialInvoke     = 0x0026B500;
inline constexpr uintptr_t kRvaSrHudDriftVTable           = 0x01A63E40;
inline constexpr uintptr_t kRvaSrHudDriftGuard            = 0x01A63E60;
inline constexpr uintptr_t kRvaOrigHudDriftInvoke         = 0x0026B870;
inline constexpr uintptr_t kRvaSrHudRaceAltVTable         = 0x01A63E68;
inline constexpr uintptr_t kRvaSrHudRaceAltGuard          = 0x01A63E88;
inline constexpr uintptr_t kRvaOrigHudRaceAltInvoke       = 0x0026B7C0;
inline constexpr uintptr_t kRvaSrHudCrossDiscVTable       = 0x01A63E90;
inline constexpr uintptr_t kRvaSrHudCrossDiscGuard        = 0x01A63EB0;
inline constexpr uintptr_t kRvaOrigHudCrossDiscInvoke     = 0x0026B710;
inline constexpr uintptr_t kRvaSrHudEliminationVTable     = 0x01A63EB8;
inline constexpr uintptr_t kRvaSrHudEliminationGuard      = 0x01A63ED8;
inline constexpr uintptr_t kRvaOrigHudEliminationInvoke   = 0x0026B660;
inline constexpr uintptr_t kRvaSrHudDemolitionVTable      = 0x01A63EE0;
inline constexpr uintptr_t kRvaSrHudDemolitionGuard       = 0x01A63F00;
inline constexpr uintptr_t kRvaOrigHudDemolitionInvoke    = 0x0026B2C0;
inline constexpr uintptr_t kRvaSrHudEnduranceVTable       = 0x01A63F08;
inline constexpr uintptr_t kRvaSrHudEnduranceGuard        = 0x01A63F28;
inline constexpr uintptr_t kRvaOrigHudEnduranceInvoke     = 0x0026B420;
inline constexpr uintptr_t kRvaSrHudTestDriveVTable       = 0x01A8F9E0;
inline constexpr uintptr_t kRvaSrHudTestDriveGuard        = 0x01A8FA00;
inline constexpr uintptr_t kRvaOrigHudTestDriveInvoke     = 0x00677AE0;

// ----------------------------------------------------------------------------
// Options -> Gameplay Screen (.udata / .srdata)
// ----------------------------------------------------------------------------
inline constexpr uintptr_t kRvaOrigOnBack                 = 0x004614D0;
inline constexpr uintptr_t kRvaOrigOnApply                = 0x00461650;
inline constexpr uintptr_t kRvaOrigInfoPanelInvoke        = 0x00461710;
inline constexpr uintptr_t kRvaOrigFovFormatterInvoke     = 0x00461770;
inline constexpr uintptr_t kRvaOrigOnRestoreDefaults      = 0x004617C0;
inline constexpr uintptr_t kRvaGameplayOrigDtor           = 0x0046B740; // OptionsGameplayScreen::dtor (slot [1])
inline constexpr uintptr_t kRvaGameplayHasDiffChanges     = 0x0046C720; // OptionsGameplayScreen::HasDifficultyChanged(screen)
inline constexpr uintptr_t kRvaGameplayOrigCanSwitchTab   = 0x0046F240; // OptionsGameplayScreen::CanSwitchTab (slot [38])
inline constexpr uintptr_t kRvaGameplayShowDialog         = 0x004706E0; // OptionsGameplayScreen::ShowDialog(screen, &dlgSlot, kind)
inline constexpr uintptr_t kRvaHasVanillaChanges          = 0x00472180; // OptionsGameplayScreen::HasUnsavedChanges(screen)

inline constexpr uintptr_t kRvaGameplayPrimaryVTable      = 0x014DF2A0; // OptionsGameplayScreen primary vtable (44 slots [0..43])

inline constexpr uintptr_t kRvaSrOnApplyVTable            = 0x01A76358;
inline constexpr uintptr_t kRvaSrOnApplyGuard             = 0x01A76378;
inline constexpr uintptr_t kRvaSrOnBackVTable             = 0x01A76380;
inline constexpr uintptr_t kRvaSrOnBackGuard              = 0x01A763A0;
inline constexpr uintptr_t kRvaSrOnRestoreVTable          = 0x01A763A8;
inline constexpr uintptr_t kRvaSrOnRestoreGuard           = 0x01A763C8;
inline constexpr uintptr_t kRvaSrInfoPanelVTable          = 0x01A763D0;
inline constexpr uintptr_t kRvaSrInfoPanelGuard           = 0x01A763F0;
inline constexpr uintptr_t kRvaSrVanillaFovVTable         = 0x01A76470;

// ----------------------------------------------------------------------------
// Options -> Video Screen (.udata / .srdata)
// ----------------------------------------------------------------------------
inline constexpr uintptr_t kRvaVideoGetResolutionByIdx    = 0x004983F0; // read-only: (screen+0x488, outWH[2], videoCfg, idx)
inline constexpr uintptr_t kRvaOrigVideoOnApplyInvoke     = 0x00499150;
inline constexpr uintptr_t kRvaOrigVideoInfoPanelInvoke = 0x00499250;
inline constexpr uintptr_t kRvaOrigVideoOnBackInvoke      = 0x004992F0;
inline constexpr uintptr_t kRvaOrigVideoOnRestoreInvoke   = 0x00499410;
inline constexpr uintptr_t kRvaOrigVideoTab1FirstInvoke   = 0x00499460;

inline constexpr uintptr_t kRvaSrVideoOnApplyVTable       = 0x01A77C28;
inline constexpr uintptr_t kRvaSrVideoOnApplyGuard        = 0x01A77C48;
inline constexpr uintptr_t kRvaSrVideoOnBackVTable        = 0x01A77C50;
inline constexpr uintptr_t kRvaSrVideoOnBackGuard         = 0x01A77C70;
inline constexpr uintptr_t kRvaSrVideoOnRestoreVTable     = 0x01A77C78;
inline constexpr uintptr_t kRvaSrVideoOnRestoreGuard      = 0x01A77C98;
inline constexpr uintptr_t kRvaSrVideoInfoPanelVTable     = 0x01A77CA0;
inline constexpr uintptr_t kRvaSrVideoInfoPanelGuard      = 0x01A77CC0;
inline constexpr uintptr_t kRvaSrVideoTab1FirstVTable     = 0x01A77FE8;
inline constexpr uintptr_t kRvaSrVideoTab1FirstGuard      = 0x01A78008;

// ----------------------------------------------------------------------------
// Options -> Audio & Controls (Edit Device) Screens (.udata / .srdata)
// ----------------------------------------------------------------------------
inline constexpr uintptr_t kRvaOrigAudioOnApplyInvoke     = 0x0047A780;
inline constexpr uintptr_t kRvaOrigAudioInfoPanelInvoke = 0x0047A7B0;
inline constexpr uintptr_t kRvaOrigAudioOnBackInvoke      = 0x0047A860;
inline constexpr uintptr_t kRvaOrigAudioOnRestoreInvoke   = 0x0047A870;
inline constexpr uintptr_t kRvaAudioHasChanges            = 0x00480AE0; // OptionsAudioScreen::HasUnsavedChanges(screen)
inline constexpr uintptr_t kRvaSrAudioOnApplyVTable       = 0x01A773B8;
inline constexpr uintptr_t kRvaSrAudioOnApplyGuard        = 0x01A773D8;
inline constexpr uintptr_t kRvaSrAudioOnBackVTable        = 0x01A773E0;
inline constexpr uintptr_t kRvaSrAudioOnBackGuard         = 0x01A77400;
inline constexpr uintptr_t kRvaSrAudioOnRestoreVTable     = 0x01A77408;
inline constexpr uintptr_t kRvaSrAudioOnRestoreGuard      = 0x01A77428;
inline constexpr uintptr_t kRvaSrAudioInfoPanelVTable     = 0x01A77458;
inline constexpr uintptr_t kRvaSrAudioInfoPanelGuard      = 0x01A77478;

inline constexpr uintptr_t kRvaOrigEditDevFfbBoolDestroy  = 0x0047A790;
inline constexpr uintptr_t kRvaOrigEditDevOnBackInvoke    = 0x00482150;
inline constexpr uintptr_t kRvaOrigEditDevInfoPanelInvoke = 0x004822D0;
inline constexpr uintptr_t kRvaOrigEditDevOnApplyInvoke   = 0x004823D0;
inline constexpr uintptr_t kRvaOrigEditDevFfbBoolMove     = 0x00482430;
inline constexpr uintptr_t kRvaOrigEditDevFfbBoolInvoke   = 0x00482440;
inline constexpr uintptr_t kRvaEditDevOrigDtor            = 0x00486D00; // OptionsEditDeviceScreen::dtor (slot [1])
inline constexpr uintptr_t kRvaEditDevValidateBindings    = 0x004874A0; // OptionsEditDeviceScreen::ValidateBindings(screen, &dlgSlot)
inline constexpr uintptr_t kRvaEditDevOrigCanSwitchTab    = 0x00488BD0; // OptionsEditDeviceScreen::CanSwitchTab (slot [38])
inline constexpr uintptr_t kRvaEditDevHasChanges          = 0x00489DD0; // OptionsEditDeviceScreen::HasUnsavedChanges(screen)
inline constexpr uintptr_t kRvaEditDevOrigUpdate          = 0x0048BC80; // OptionsEditDeviceScreen::Update (slot [14])
inline constexpr uintptr_t kRvaEditDevPrimaryVTable       = 0x014E2CA8; // OptionsEditDeviceScreen primary vtable (44 slots [0..43])
inline constexpr uintptr_t kRvaSrEditDevOnApplyVTable     = 0x01A776D8;
inline constexpr uintptr_t kRvaSrEditDevOnApplyGuard      = 0x01A776F8;
inline constexpr uintptr_t kRvaSrEditDevOnBackVTable      = 0x01A77700;
inline constexpr uintptr_t kRvaSrEditDevOnBackGuard       = 0x01A77720;
inline constexpr uintptr_t kRvaSrEditDevInfoPanelVTable   = 0x01A77778;
inline constexpr uintptr_t kRvaSrEditDevInfoPanelGuard    = 0x01A77798;
inline constexpr uintptr_t kRvaSrEditDevFfbBoolVTable     = 0x01A77A20;
inline constexpr uintptr_t kRvaSrEditDevFfbBoolGuard      = 0x01A77A40;

// ----------------------------------------------------------------------------
// Main Menu -> Options List Screen (.udata / .srdata)
// ----------------------------------------------------------------------------
inline constexpr uintptr_t kRvaOptClickGameplay           = 0x00410EC0;
inline constexpr uintptr_t kRvaOptClickControls           = 0x00416C60;
inline constexpr uintptr_t kRvaOptClickEaAccount          = 0x00476C00;
inline constexpr uintptr_t kRvaOptClickVideo              = 0x00476C40;
inline constexpr uintptr_t kRvaOptClickSaveManagement     = 0x00476C90;
inline constexpr uintptr_t kRvaOptClickAudio              = 0x00476CD0;
inline constexpr uintptr_t kRvaOptClickLegal              = 0x00476D10;
inline constexpr uintptr_t kRvaOptClickCredits            = 0x00476D50;
inline constexpr uintptr_t kRvaOrigBackPromptInvoke       = 0x00476D90; // -> 0x476F00
inline constexpr uintptr_t kRvaSrBackPromptVTable         = 0x01A77130;
inline constexpr uintptr_t kRvaSrBackPromptGuard          = 0x01A77150;

// ----------------------------------------------------------------------------
// BootFlow / Intro Skip (.udata / .srdata)
// ----------------------------------------------------------------------------
inline constexpr uintptr_t kRvaSplashOnStartPressed       = 0x004E3D80; // calls 0x4E4CA0(screen), sets result=1, disables input
inline constexpr uintptr_t kRvaOrigCreateAntiEpileptic    = 0x00603BE0;
inline constexpr uintptr_t kRvaOrigCreateSplashScreen     = 0x00603C90;
inline constexpr uintptr_t kRvaOrigCreateLegalScreen      = 0x00603EA0;
inline constexpr uintptr_t kRvaOrigVideoFactoryMove       = 0x00603F50;
inline constexpr uintptr_t kRvaOrigCreateVideoScreen      = 0x00603FA0;
inline constexpr uintptr_t kRvaOrigVideoFactoryDestroy    = 0x00604050;
inline constexpr uintptr_t kRvaSrBootVideoVTable          = 0x01A8D6B8;
inline constexpr uintptr_t kRvaSrBootVideoGuard           = 0x01A8D6D8;
inline constexpr uintptr_t kRvaSrBootEpilepticVTable      = 0x01A8D6E0;
inline constexpr uintptr_t kRvaSrBootEpilepticGuard       = 0x01A8D700;
inline constexpr uintptr_t kRvaSrBootLegalVTable          = 0x01A8D708;
inline constexpr uintptr_t kRvaSrBootLegalGuard           = 0x01A8D728;
inline constexpr uintptr_t kRvaSrBootSplashVTable         = 0x01A8D730;
inline constexpr uintptr_t kRvaSrBootSplashGuard          = 0x01A8D750;

// ----------------------------------------------------------------------------
// Sponsor & Objective Progress Fix (.udata / .rdata / .srdata)
// ----------------------------------------------------------------------------
inline constexpr uintptr_t kRvaObjectiveReset             = 0x002D7430; // Objective::Reset (Denuvo VM)
inline constexpr uintptr_t kRvaSponsorFindById            = 0x00301230; // PlayerSponsorSystem::FindSponsor(this, id)
inline constexpr uintptr_t kRvaSponsorSetObjectivesActive = 0x00301E90; // SetSponsorObjectivesActive(this, id, &playerId, active)
inline constexpr uintptr_t kRvaSponsorTileSelectInvoke    = 0x004B11B0; // PlayerSponsorsScreen tile click -> 0x4B2790
inline constexpr uintptr_t kRvaSponsorButtonSelectInvoke  = 0x004B1220; // PlayerSponsorsScreen select btn -> 0x4B2790

inline constexpr uintptr_t kRvaHitTotalReqVTable          = 0x014AF7A8; // 28 slots [0..27], +0x98 CalcBaseline
inline constexpr uintptr_t kRvaRepeatComponentVTable      = 0x014B1B40; // 28 slots [0..27], +0xD8 GetTotalProgress
inline constexpr uintptr_t kRvaObjectiveSystemPrimaryVTable = 0x014B3AE0; // ObjectiveSystem primary vtable
inline constexpr uintptr_t kRvaObjectiveSystemSaveVTable  = 0x014B3C38; // 15 slots [0..14]
inline constexpr uintptr_t kRvaSponsorObjectiveVTable     = 0x014B3ED8; // 13 slots [0..12]
inline constexpr uintptr_t kRvaPlayerSponsorPrimaryVTable = 0x014B4EF0; // PlayerSponsorSystem primary vtable
inline constexpr uintptr_t kRvaPlayerSponsorSaveVTable    = 0x014B5048; // 15 slots [0..14]

inline constexpr uintptr_t kRvaGlobalAppRootPtr           = 0x01A57298; // App singleton pointer -> gameServices
inline constexpr uintptr_t kRvaSrSponsorBtnSelectVTable   = 0x01A78B70; // capture[0] = PlayerSponsorsScreen*
inline constexpr uintptr_t kRvaSrSponsorBtnSelectGuard    = 0x01A78B90;
inline constexpr uintptr_t kRvaSrSponsorTileSelectVTable  = 0x01A78C10; // [capture[0] + 0x18] = PlayerSponsorsScreen*
inline constexpr uintptr_t kRvaSrSponsorTileSelectGuard   = 0x01A78C30;

// ----------------------------------------------------------------------------
// NeCMUIRenderer / HUD Curve (.udata / .rdata)
// ----------------------------------------------------------------------------
inline constexpr uintptr_t kRvaNullElementRender          = 0x008C9CA0; // NullElement::Render(elem, renderer)
inline constexpr uintptr_t kRvaNullElementVTable          = 0x01556FF8; // 7 slots [0..6], [1] dtor 0x8C3550, [4] Render 0x8C9CA0
inline constexpr uintptr_t kRvaNeCmuiRendererVTable       = 0x01839488; // 26 slots [0..25], [1] Flush 0xD61200, [16] Clear 0xD40D80, [17..19] Submit 0xD40D10
inline constexpr uintptr_t kRvaNeCmuiFxaaRendererVTable   = 0x01839560; // 26 slots [0..25]
inline constexpr uintptr_t kRvaNeCmuiOffscreenRendererVTable = 0x01839850; // 26 slots [0..25]
inline constexpr uintptr_t kRvaNeCmuiGeneratorVTable      = 0x018396E8; // 8 slots [0..7], [1] dtor 0xD3EB50, [2] Generate 0xD5E780

// ----------------------------------------------------------------------------
// System Events / Unfocused Auto-Pause (.udata / .rdata)
// ----------------------------------------------------------------------------
inline constexpr uintptr_t kRvaGameServicesOnEvent7       = 0x0056D9D0;
inline constexpr uintptr_t kRvaGameServicesOnEvent8       = 0x0056DD30;
inline constexpr uintptr_t kRvaGameServicesOnEvent11      = 0x0056DD90; // WindowFocusChanged (Denuvo VM, flag=0 lost / 1 gained)
inline constexpr uintptr_t kRvaRaceFlowOnEvent7           = 0x0066BBC0;
inline constexpr uintptr_t kRvaRaceFlowOnFocusLost        = 0x0066BBF0;
inline constexpr uintptr_t kRvaEvent7PreNotify            = 0x00A565D0;
inline constexpr uintptr_t kRvaRenderProxyCtor            = 0x00A6CEC0;
inline constexpr uintptr_t kRvaRenderProxyDtor            = 0x00A722E0;
inline constexpr uintptr_t kRvaRenderProxySetFlag         = 0x00AA2080;
inline constexpr uintptr_t kRvaEventMgrVTable             = 0x0155F8A8;
inline constexpr uintptr_t kRvaThreadSafeEventMgrVTable   = 0x0155F8F0;

// ----------------------------------------------------------------------------
// Vehicle Collision Assistance / Contact Dispatch (.udata / .rdata / .srdata)
// ----------------------------------------------------------------------------
inline constexpr uintptr_t kRvaAiServiceUpdate            = 0x0011AD30; // void(void* aiSvc, float dt) AIService vtable [39] (calls 0x11B700)
inline constexpr uintptr_t kRvaFnContactDispatch          = 0x005310C0; // void(Contact* c) contact pre-solve dispatch
inline constexpr uintptr_t kRvaVehicleControlUpdate       = 0x0075E080; // void(void* vcs, float dt) VehicleControlService vtable [37] (writes p8+0x26D4)
inline constexpr uintptr_t kRvaPhysicsSolverSolve         = 0x00C7A200; // int(void* solver, void* island, float dt)
inline constexpr uintptr_t kRvaAiServiceVTable            = 0x0148A668; // AIService vtable sanity check
inline constexpr uintptr_t kRvaGameServicesVTable         = 0x014A87A0; // GameServices vtable sanity check
inline constexpr uintptr_t kRvaGridVehicleComponentVTable = 0x014F22D0; // GridVehicleComponent vtable ([+0xC8]=GameVehicle*)
inline constexpr uintptr_t kRvaGameModuleVTable           = 0x014F5C08; // GameModule vtable sanity check
inline constexpr uintptr_t kRvaAiConfigParamVTable        = 0x0150AC50; // AIConfigParam vtable (entry +0x00)
inline constexpr uintptr_t kRvaAiConfigVTable             = 0x0150DDA0; // AIConfig primary vtable (0x2ED entries at +0x18, stride 0x28)
inline constexpr uintptr_t kRvaVehicleControlSvcVTable    = 0x0151A6D0; // VehicleControlService primary vtable (43 slots [0..42], at GameModule+0x160)
inline constexpr uintptr_t kRvaPhysicsSolverVTable        = 0x01828580; // Solver vtable (32 slots [0..31], [7]=Solve)
inline constexpr uintptr_t kRvaPhysicsRigidBodyVTable     = 0x01828650; // RigidBody vtable sanity check
inline constexpr uintptr_t kRvaSrAiAntiSlideGripOutward   = 0x01A0B374; // .srdata float (vanilla 0.10f), outward slip boost read at 0x11B958
inline constexpr uintptr_t kRvaSrAiAntiSlideGripInward    = 0x01A0B378; // .srdata float (vanilla 0.05f), inward slip boost read at 0x11B962
inline constexpr uintptr_t kRvaSrLastContactPtr           = 0x01A7BDB0; // Last Contact* deduplicated by 0x5310C0
inline constexpr uintptr_t kRvaSrContactDispatchTable     = 0x01A7BDD0; // 2x fn* -> 0x5310C0 (car-vs-car / car-vs-world)
inline constexpr uintptr_t kRvaSrCollisionAssistance      = 0x01A7BE00; // 0x5C-byte struct loaded by 0x532420
inline constexpr uintptr_t kRvaSrVehicleManagerRoot       = 0x01A92A90; // .srdata ptr -> +0x20 GameServices -> +0x100 GameModule -> +0x280 AIService
inline constexpr uintptr_t kRvaSrAiPhysicsLod2Hz          = 0x01A9D8D4; // .srdata float (vanilla 300.0f), AI LOD2 Hz read at 0x7B1A18/0x7B1A63

} // namespace glmod
