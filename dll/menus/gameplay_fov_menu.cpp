#include "menus/gameplay_fov_menu.h"
#include "menus/menu_strings.h"
#include "menus/options_combo_ui.h"
#include "camera/fov_controller.h"
#include "config/settings.h"
#include "core/logger.h"
#include "hud/hud_layout.h"
#include "hud/hud_layout_preview.h"
#include "hud/hud_motion.h"
#include "hud/hud_curve.h"
#include "fixes/unfocused_pause.h"
#include "core/game_rvas.h"

#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>

namespace glmod {
namespace {

// OptionsGameplayScreen member offsets
constexpr uintptr_t kOffScreenTabMgr           = 0x268;      // +0x2D0 inside = activeTabIdx
constexpr uintptr_t kOffScreenScrollbars       = 0x270;      // Scrollbar** indexed by activeTabIdx
constexpr uintptr_t kOffTabMgrActiveTab        = 0x2D0;
constexpr uintptr_t kOffScreenFullOsdCombo     = 0x978;      // Vanilla OSD "Full" master combo (lng_options_osd_full)
constexpr uintptr_t kOffScreenApplyPrompt      = 0x1140;     // Vanilla bottom-bar "Apply" prompt widget
constexpr uintptr_t kOffScreenResult           = 0x290;      // int32_t screen result (0 = Back/Close)
constexpr uintptr_t kOffScreenFlags            = 0x298;      // uint32_t pending flags (bit 2 = 0x4 Apply)
constexpr uintptr_t kOffScreenOpenCount        = 0x1D0;      // int32_t open/busy counter
constexpr uintptr_t kOffScreenRootHolder       = 0x288;      // parent root owner passed to GetRootElement
constexpr uintptr_t kOffScreenDialog0          = 0x2C8;      // Active modal dialog handle 0
constexpr uintptr_t kOffScreenDialog1          = 0x2F0;      // Active modal dialog handle 1
constexpr uintptr_t kOffScreenDialog2          = 0x318;      // Active modal dialog handle 2
constexpr uintptr_t kOffScreenTabDiffDialogSlot = 0x338;     // Tab-switch difficulty prompt callback slot
constexpr uintptr_t kOffScreenDialog3          = 0x340;      // Active modal dialog handle 3 (tab-switch difficulty prompt)
constexpr uintptr_t kOffScreenDialog4          = 0x368;      // Active modal dialog handle 4 (apply difficulty prompt 2)
constexpr uintptr_t kOffScreenFlagDf2          = 0xDF2;      // uint8_t frontend/context flag checked before difficulty restart dialog
constexpr uintptr_t kOffScreenFlagDf4          = 0xDF4;      // uint8_t frontend/context flag checked before difficulty restart dialog

constexpr size_t    kGameplayVtableSlots       = 44;         // OptionsGameplayScreen primary vtable [0..43]
constexpr size_t    kVtableSlotScreenDtor      = 1;
constexpr size_t    kVtableSlotScreenCanSwitch = 38;

// SliderExtendedControl child sub-control offsets (each is a BaseControl/TrackBar with vtable[18] == kRvaSetHoverCallback)
constexpr uintptr_t kOffSliderPrevArrow        = 0x188;
constexpr uintptr_t kOffSliderNextArrow        = 0x190;
constexpr uintptr_t kOffSliderTrack            = 0x198;
constexpr uintptr_t kOffSliderMinVal           = 0x1D8;
constexpr uintptr_t kOffSliderMaxVal           = 0x1DC;
constexpr uintptr_t kOffComboOnChanged         = 0x1E8;
constexpr uintptr_t kOffComboLabelObj          = 0x238;
constexpr uintptr_t kOffSliderLabelObj         = 0x280;
constexpr size_t    kVtableSlotGetFocusNode    = 3;          // +0x18
constexpr size_t    kVtableSlotSetHoverCb      = 18;         // +0x90

constexpr uint32_t kWidgetTypeButton = 1;
constexpr uint32_t kWidgetTypeCombo  = 2;
constexpr uint32_t kWidgetTypeSlider = 3;

struct CmuiFuncVtable {
    void* invoke;
    void* copy;
    void* move;
    void* destroy;
};

struct CmuiFunc {
    CmuiFuncVtable* vtable;
    uint64_t capture[8];
};
static_assert(sizeof(CmuiFunc) == 0x48, "CmuiFunc must be 0x48 bytes");

struct AnimDispatchCtx {
    CmuiFunc callback;
    float delay;
    uint32_t param1;
    uint8_t flags;
    uint8_t pad51[7];
    uint32_t param2;
    uint32_t pad5C;
};
static_assert(sizeof(AnimDispatchCtx) == 0x60, "AnimDispatchCtx must be 0x60 bytes");
static_assert(offsetof(AnimDispatchCtx, delay) == 0x48, "AnimDispatchCtx::delay offset mismatch");
static_assert(offsetof(AnimDispatchCtx, param1) == 0x4C, "AnimDispatchCtx::param1 offset mismatch");
static_assert(offsetof(AnimDispatchCtx, flags) == 0x50, "AnimDispatchCtx::flags offset mismatch");
static_assert(offsetof(AnimDispatchCtx, param2) == 0x58, "AnimDispatchCtx::param2 offset mismatch");

struct SliderDesc {
    float minVal;
    float maxVal;
    float step;
    uint32_t pad;
    CmuiFunc formatter;
};
static_assert(offsetof(SliderDesc, formatter) == 0x10, "SliderDesc::formatter offset mismatch");

struct WidgetEntry {
    uint32_t widgetType;
    uint32_t pad;
    CmuiFunc factory;
};
static_assert(sizeof(WidgetEntry) == 0x50, "WidgetEntry must be 0x50 bytes");

struct TabEntry {
    const char* title;
    WidgetEntry* begin;
    WidgetEntry* end;
    WidgetEntry* cap;
};
static_assert(sizeof(TabEntry) == 0x20, "TabEntry must be 0x20 bytes");

struct SmartScreenConfig {
    TabEntry* tabsBegin;
    TabEntry* tabsEnd;
    TabEntry* tabsCap;
    const char* infoPanelName;
    CmuiFunc infoPanelFn;
};
static_assert(offsetof(SmartScreenConfig, infoPanelFn) + 8 == 0x28, "SmartScreenConfig::infoPanelFn.capture offset mismatch");

struct EngineUiString {
    char buf[16];     // Inline SSO buffer when cap < 16
    uint64_t size;
    uint64_t cap;
};
static_assert(sizeof(EngineUiString) == 0x20, "EngineUiString must be 0x20 bytes");

struct ComboOptionU8 {
    uint8_t value;
    uint8_t pad[7];
    EngineUiString label;
};
static_assert(sizeof(ComboOptionU8) == 0x28, "ComboOptionU8 must be 0x28 bytes");

struct ComboOptionU8Vec {
    ComboOptionU8* begin;
    ComboOptionU8* end;
    ComboOptionU8* cap;
};

// Engine function pointer types
using FnCopyQword           = void(*)(void* dst, const void* src);
using FnVoidCapture         = void(*)(void* capture);
using FnWidgetFactoryInvoke = void*(*)(void* capture, void** pPanel, const char** pElemPath, void** pRowElem);
using FnGetRootElement      = void**(*)(void* obj, void** outPtr);
using FnFindElementByPath   = void**(*)(void* panel, void** outPtr, const char* path);
using FnConstructSlider     = void**(*)(void** outUniquePtr, void** pElem, SliderDesc* desc);
using FnAttachWidget        = void*(*)(void* panel, void** pUniquePtr);
using FnSetSliderValue      = void(*)(void* slider, float val);
using FnSetSliderCallback   = void(*)(void* slider, CmuiFunc* cb);
using FnSetToggleValue      = uint8_t(*)(void* toggleWidget, uint8_t val);
using FnSetEngineString     = void(*)(void* engStr, const char* cstr);
using FnCreateComboValueU8  = void*(*)(void* panel, const char* elemPath, ComboOptionU8Vec* optionsVec);
using FnSetWidgetText       = void(*)(void* rootElem, void* labelObj, const char* text);
using FnCreateButtonWidget  = void*(*)(void* screen, void* panel, const char* elemPath, const char* label, CmuiFunc* onClick, uint8_t flag);
using FnAddSmartScreenWidget = void(*)(SmartScreenConfig* cfg, int tabIdx, uint32_t widgetType, CmuiFunc* factory);
using FnAddSmartScreenBoolToggle = void(*)(
    void* screen,
    void** outWidgetSlot,
    uint8_t tabIdx,
    SmartScreenConfig* cfg,
    EngineUiString* label,
    CmuiFunc* onValueChanged,
    CmuiFunc* postCreateCb
);
using FnGetLocalizedString  = const char*(*)(void* screen, const char* lngKey);
using FnHasVanillaChanges   = uint8_t(*)(void* screen);
using FnUiSetBool           = void(*)(void* uiElem, uint8_t val);
using FnGetUiAllocator      = void*(*)();
using FnSetHoverCallback    = void(*)(void* widget, CmuiFunc* cb);
using FnHoverStateCb        = void(*)(void* capture, const uint32_t* focusStatePtr);
using FnTextElemSetText     = void(*)(void* textElem, const char* text);
using FnCaptureCopyMove     = void(*)(void* dst, const void* src);
using FnFocusWidget         = void(*)(void* focusTarget);
using FnGetFocusNode        = void*(*)(void* widget);
using FnSetOnNavigate       = void(*)(void* focusNode, CmuiFunc* cb);
using FnScrollbarSetValue   = void(*)(void* scrollbar, float value, uint8_t notify);
using FnOnNavigateInvoke    = uint8_t(*)(void* capture, const int32_t* pDirX, const int32_t* pDirY);

constexpr int kTabIdxGameplay = 0;
constexpr int kTabIdxOsd      = 2;
constexpr uintptr_t kOffScreenInfoPanelElem = 0x8A0;
constexpr uintptr_t kOffScreenInfoLabelElem = 0x8A8;

enum class NavWrapMode : uint64_t {
    GameplayBottomDown = 1,
    FovBackUp          = 2,
    OsdBottomDown      = 3,
    HudMotionBackUp    = 4,
    HudMotionTailDown  = 5,
    HudLayoutBackUp    = 6,
};

enum HudLayoutComboKind : uint64_t {
    HUD_LAYOUT_COMBO_ENABLED = 0,
    HUD_LAYOUT_COMBO_PREVENT_OVERLAP = 1,
    HUD_LAYOUT_COMBO_PREVIEW_MODE = 2,
    HUD_LAYOUT_COMBO_ANCHOR = 3,
    HUD_LAYOUT_COMBO_ALIGN = 4,
    HUD_LAYOUT_COMBO_TIMING_ALIGN = 5,
    HUD_LAYOUT_COMBO_MIRROR = 6,
    HUD_LAYOUT_COMBO_TEAMMATE_INFO_MODE = 7,
    HUD_LAYOUT_COMBO_DRIVER_ICON = 8,
    HUD_LAYOUT_COMBO_MINIMAP_ICON_AUTO_SCALE = 9,
    HUD_LAYOUT_COMBO_MINIMAP_TYPE = 10,
    HUD_LAYOUT_COMBO_MINIMAP_AUTO_ROTATE = 11,
    HUD_LAYOUT_COMBO_CURVE_MODE = 12,
    HUD_LAYOUT_COMBO_PAUSE_WHILE_UNFOCUSED = 13,
    HUD_LAYOUT_COMBO_AUTOSAVE_SETTINGS = 14,
    HUD_LAYOUT_COMBO_COLLISION_FIX = 15,
};

enum HudLayoutSliderKind : uint64_t {
    HUD_LAYOUT_SLIDER_GLOBAL_SCALE = 0,
    HUD_LAYOUT_SLIDER_SAFE_WIDTH = 1,
    HUD_LAYOUT_SLIDER_SAFE_HEIGHT = 2,
    HUD_LAYOUT_SLIDER_POS_X = 3,
    HUD_LAYOUT_SLIDER_POS_Y = 4,
    HUD_LAYOUT_SLIDER_ELEM_SCALE = 5,
    HUD_LAYOUT_SLIDER_MINIMAP_RADIUS = 6,
    HUD_LAYOUT_SLIDER_MINIMAP_ICON_SIZE = 7,
    HUD_LAYOUT_SLIDER_MINIMAP_BG_OPACITY = 8,
    HUD_LAYOUT_SLIDER_CURVE_STRENGTH = 9,
};

struct GameplayMenuState {
    void* currentScreen = nullptr;
    bool inFovSubmenu = false;
    bool inHudMotionSubmenu = false;
    int activeHudElemSubmenu = -1; // -1 = none; 0..HUD_ELEM_COUNT-1 = inside that element's submenu
    bool suppressSliderCb = false;
    bool suppressToggleCb = false;
    bool suppressLayoutCb = false;
    void* activeCustomHoverCtrl = nullptr;
    void* lastHoverSoundGroup = nullptr;
    ULONGLONG lastHoverLeaveTick = 0;

    ptrdiff_t expectedGameplayCount = 0;
    ptrdiff_t invokedGameplayCount = 0;
    std::vector<void*> gameplayRows;
    std::vector<void*> gameplayWidgets;
    void* fovSubmenuBtn = nullptr;
    void* pauseWhileUnfocusedToggle = nullptr;
    bool savedPauseWhileUnfocused = true;
    void* autosaveSettingsToggle = nullptr;
    bool savedAutosaveSettings = false;
    void* collisionFixCombo = nullptr;
    CollisionFixPreset savedCollisionFixPreset = COLLISION_FIX_VANILLA;
    void* fovBackBtn = nullptr;
    std::vector<void*> fovSubmenuRows;
    std::vector<void*> fovSubmenuWidgets;
    void* cameraSliders[CAM_COUNT] = {};
    float savedFovDeg[CAM_COUNT] = {};

    ptrdiff_t expectedOsdCount = 0;
    ptrdiff_t invokedOsdCount = 0;
    std::vector<void*> osdRows;
    std::vector<void*> osdWidgets;
    void* hudMotionBtn = nullptr;
    void* hudMotionBackBtn = nullptr;
    std::vector<void*> hudMotionSubmenuRows;
    std::vector<void*> hudMotionSubmenuWidgets;
    void* hudMotionSliders[HUD_MOTION_COUNT] = {};
    float savedHudMotion[HUD_MOTION_COUNT] = {};
    void* hudMotionRollToggle = nullptr;
    bool savedHudMotionRoll = kHudMotionRollDefault;
    void* hudCurveCombo = nullptr;
    void* hudCurveStrengthSlider = nullptr;
    void* hudCurveStrengthRow = nullptr;
    HudCurveMode savedHudCurveMode = HUD_CURVE_OFF;
    float savedHudCurveStrengthPct = kHudCurveStrengthDefault;

    // HUD Layout global controls (live on main OSD tab) & per-element submenu widgets
    void* hudLayoutBackBtn = nullptr;
    void* hudLayoutResetBtn = nullptr;
    void* hudLayoutEnabledToggle = nullptr;
    void* hudLayoutGlobalScaleSlider = nullptr;
    void* hudLayoutSafeWidthSlider = nullptr;
    void* hudLayoutSafeHeightSlider = nullptr;
    void* hudLayoutOverlapToggle = nullptr;
    void* hudLayoutPreviewCombo = nullptr;
    void* hudLayoutAnchorCombo = nullptr;
    void* hudLayoutAlignCombo = nullptr;
    void* hudLayoutAlignRow = nullptr;
    void* hudLayoutTimingAlignCombo = nullptr;
    void* hudLayoutTimingAlignRow = nullptr;
    void* hudLayoutMirrorCombo = nullptr;
    void* hudLayoutMirrorRow = nullptr;
    void* hudLayoutTeammateInfoCombo = nullptr;
    void* hudLayoutTeammateInfoRow = nullptr;
    void* hudLayoutDriverIconCombo = nullptr;
    void* hudLayoutDriverIconRow = nullptr;
    void* hudLayoutPosXSlider = nullptr;
    void* hudLayoutPosYSlider = nullptr;
    void* hudLayoutElemScaleSlider = nullptr;
    void* hudLayoutMinimapRadiusSlider = nullptr;
    void* hudLayoutMinimapRadiusRow = nullptr;
    void* hudLayoutMinimapIconSizeSlider = nullptr;
    void* hudLayoutMinimapIconSizeRow = nullptr;
    void* hudLayoutMinimapIconAutoScaleToggle = nullptr;
    void* hudLayoutMinimapIconAutoScaleRow = nullptr;
    void* hudLayoutMinimapTypeCombo = nullptr;
    void* hudLayoutMinimapTypeRow = nullptr;
    void* hudLayoutMinimapAutoRotateToggle = nullptr;
    void* hudLayoutMinimapAutoRotateRow = nullptr;
    void* hudLayoutMinimapBgOpacitySlider = nullptr;
    void* hudLayoutMinimapBgOpacityRow = nullptr;
    void* hudElemSubmenuBtns[HUD_ELEM_COUNT] = {};
    void* hudElemVanillaToggleRow[HUD_ELEM_COUNT] = {};
    void* hudLayoutBackRow = nullptr;
    void* hudLayoutElemScaleRow = nullptr;
    void* hudLayoutResetRow = nullptr;
    std::vector<void*> hudElemSharedRows;
    std::vector<void*> hudElemSharedWidgets;
    int selectedHudElement = 0;
    int hoveredHudElem = -1;
    bool previewCurrentlyShown = false;
    float lastPreviewAspect = 0.0f;
    HudLayoutSettings savedHudLayout{};

    void Reset(void* screen) {
        currentScreen = screen;
        inFovSubmenu = false;
        inHudMotionSubmenu = false;
        activeHudElemSubmenu = -1;
        suppressSliderCb = false;
        suppressToggleCb = false;
        suppressLayoutCb = false;
        activeCustomHoverCtrl = nullptr;
        lastHoverSoundGroup = nullptr;
        lastHoverLeaveTick = 0;

        expectedGameplayCount = 0;
        invokedGameplayCount = 0;
        gameplayRows.clear();
        gameplayWidgets.clear();
        fovSubmenuBtn = nullptr;
        pauseWhileUnfocusedToggle = nullptr;
        savedPauseWhileUnfocused = true;
        autosaveSettingsToggle = nullptr;
        savedAutosaveSettings = false;
        collisionFixCombo = nullptr;
        savedCollisionFixPreset = COLLISION_FIX_VANILLA;
        fovBackBtn = nullptr;
        fovSubmenuRows.clear();
        fovSubmenuWidgets.clear();
        for (int i = 0; i < CAM_COUNT; ++i) {
            cameraSliders[i] = nullptr;
            savedFovDeg[i] = 0.0f;
        }

        expectedOsdCount = 0;
        invokedOsdCount = 0;
        osdRows.clear();
        osdWidgets.clear();
        hudMotionBtn = nullptr;
        hudMotionBackBtn = nullptr;
        hudMotionSubmenuRows.clear();
        hudMotionSubmenuWidgets.clear();
        for (int i = 0; i < HUD_MOTION_COUNT; ++i) {
            hudMotionSliders[i] = nullptr;
            savedHudMotion[i] = kHudMotionSlots[i].defaultVal;
        }
        hudMotionRollToggle = nullptr;
        savedHudMotionRoll = kHudMotionRollDefault;
        hudCurveCombo = nullptr;
        hudCurveStrengthSlider = nullptr;
        hudCurveStrengthRow = nullptr;
        savedHudCurveMode = HUD_CURVE_OFF;
        savedHudCurveStrengthPct = kHudCurveStrengthDefault;

        hudLayoutBackBtn = nullptr;
        hudLayoutResetBtn = nullptr;
        hudLayoutEnabledToggle = nullptr;
        hudLayoutGlobalScaleSlider = nullptr;
        hudLayoutSafeWidthSlider = nullptr;
        hudLayoutSafeHeightSlider = nullptr;
        hudLayoutOverlapToggle = nullptr;
        hudLayoutPreviewCombo = nullptr;
        hudLayoutAnchorCombo = nullptr;
        hudLayoutAlignCombo = nullptr;
        hudLayoutAlignRow = nullptr;
        hudLayoutTimingAlignCombo = nullptr;
        hudLayoutTimingAlignRow = nullptr;
        hudLayoutMirrorCombo = nullptr;
        hudLayoutMirrorRow = nullptr;
        hudLayoutTeammateInfoCombo = nullptr;
        hudLayoutTeammateInfoRow = nullptr;
        hudLayoutDriverIconCombo = nullptr;
        hudLayoutDriverIconRow = nullptr;
        hudLayoutPosXSlider = nullptr;
        hudLayoutPosYSlider = nullptr;
        hudLayoutElemScaleSlider = nullptr;
        hudLayoutMinimapRadiusSlider = nullptr;
        hudLayoutMinimapRadiusRow = nullptr;
        hudLayoutMinimapIconSizeSlider = nullptr;
        hudLayoutMinimapIconSizeRow = nullptr;
        hudLayoutMinimapIconAutoScaleToggle = nullptr;
        hudLayoutMinimapIconAutoScaleRow = nullptr;
        hudLayoutMinimapTypeCombo = nullptr;
        hudLayoutMinimapTypeRow = nullptr;
        hudLayoutMinimapAutoRotateToggle = nullptr;
        hudLayoutMinimapAutoRotateRow = nullptr;
        hudLayoutMinimapBgOpacitySlider = nullptr;
        hudLayoutMinimapBgOpacityRow = nullptr;
        hudLayoutBackRow = nullptr;
        hudLayoutElemScaleRow = nullptr;
        hudLayoutResetRow = nullptr;
        for (int i = 0; i < HUD_ELEM_COUNT; ++i) {
            hudElemSubmenuBtns[i] = nullptr;
            hudElemVanillaToggleRow[i] = nullptr;
        }
        hudElemSharedRows.clear();
        hudElemSharedWidgets.clear();
        selectedHudElement = 0;
        hoveredHudElem = -1;
        previewCurrentlyShown = false;
        lastPreviewAspect = 0.0f;
        savedHudLayout.ResetToDefaults();
    }
};

uintptr_t g_exeBase = 0;
GameplayMenuState g_ui;

// Static CmuiFunc vtables living in our DLL (no heap lifetime issues)
CmuiFuncVtable g_fovFormatterVtable{};
CmuiFuncVtable g_hudPosFormatterVtable{};
CmuiFuncVtable g_hudScaleFormatterVtable{};
CmuiFuncVtable g_gameplayRowSpyVtable{};
CmuiFuncVtable g_pauseUnfocusedFactoryVtable{};
CmuiFuncVtable g_autosaveSettingsFactoryVtable{};
CmuiFuncVtable g_collisionFixFactoryVtable{};
CmuiFuncVtable g_fovSubmenuBtnFactoryVtable{};
CmuiFuncVtable g_backBtnFactoryVtable{};
CmuiFuncVtable g_camSliderFactoryVtable{};
CmuiFuncVtable g_openSubmenuClickVtable{};
CmuiFuncVtable g_closeSubmenuClickVtable{};
CmuiFuncVtable g_camSliderChangedVtable{};

CmuiFuncVtable g_osdRowSpyVtable{};
CmuiFuncVtable g_osdMovedToggleSpyVtable{};
CmuiFuncVtable g_hudMotionBtnFactoryVtable{};
CmuiFuncVtable g_hudMotionBackBtnFactoryVtable{};
CmuiFuncVtable g_hudMotionSliderFactoryVtable{};
CmuiFuncVtable g_openHudMotionClickVtable{};
CmuiFuncVtable g_closeHudMotionClickVtable{};
CmuiFuncVtable g_hudMotionSliderChangedVtable{};
CmuiFuncVtable g_hudMotionRollChangedVtable{};
CmuiFuncVtable g_hudMotionRollPostCreateVtable{};
CmuiFuncVtable g_hudMotionRollSpyVtable{};

CmuiFuncVtable g_hudElemBtnFactoryVtable{};
CmuiFuncVtable g_hudLayoutBackBtnFactoryVtable{};
CmuiFuncVtable g_hudLayoutResetBtnFactoryVtable{};
CmuiFuncVtable g_hudLayoutComboFactoryVtable{};
CmuiFuncVtable g_hudLayoutSliderFactoryVtable{};
CmuiFuncVtable g_openHudElemClickVtable{};
CmuiFuncVtable g_closeHudElemClickVtable{};
CmuiFuncVtable g_resetHudLayoutElemClickVtable{};
CmuiFuncVtable g_hudLayoutComboChangedVtable{};
CmuiFuncVtable g_hudLayoutSliderChangedVtable{};

CmuiFuncVtable g_customHoverInfoVtable{};
CmuiFuncVtable g_customNavWrapVtable{};

void CopyCapture2(void* dst, const void* src) {
    std::memcpy(dst, src, 16);
}

void CopyCapture5(void* dst, const void* src) {
    std::memcpy(dst, src, 40);
}

void NoopDestroy(void*) {}

bool SafeReadPtr(uintptr_t addr, void** outVal) {
    if (!addr || !outVal) return false;
    __try {
        *outVal = *reinterpret_cast<void* const*>(addr);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        *outVal = nullptr;
        return false;
    }
}

bool SafeWritePtr(uintptr_t addr, void* val) {
    if (!addr) return false;
    __try {
        *reinterpret_cast<void**>(addr) = val;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool SafeCloneVtable(void* srcVt, void** dst, size_t count) {
    if (!srcVt || !dst || count == 0) return false;
    for (size_t i = 0; i < count; ++i) {
        if (!SafeReadPtr(reinterpret_cast<uintptr_t>(srcVt) + i * sizeof(void*), &dst[i])) {
            return false;
        }
    }
    return true;
}

bool SafeReadI32(uintptr_t addr, int32_t* outVal) {
    if (!addr || !outVal) return false;
    __try {
        *outVal = *reinterpret_cast<const int32_t*>(addr);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        *outVal = 0;
        return false;
    }
}

bool SafeReadU8(uintptr_t addr, uint8_t* outVal) {
    if (!addr || !outVal) return false;
    __try {
        *outVal = *reinterpret_cast<const uint8_t*>(addr);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        *outVal = 0;
        return false;
    }
}

bool SafeReadU32(uintptr_t addr, uint32_t* outVal) {
    if (!addr || !outVal) return false;
    __try {
        *outVal = *reinterpret_cast<const uint32_t*>(addr);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        *outVal = 0;
        return false;
    }
}

bool SafeWriteU32(uintptr_t addr, uint32_t val) {
    if (!addr) return false;
    __try {
        *reinterpret_cast<uint32_t*>(addr) = val;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool SafeWriteI32(uintptr_t addr, int32_t val) {
    if (!addr) return false;
    __try {
        *reinterpret_cast<int32_t*>(addr) = val;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool SafeWriteFloat(uintptr_t addr, float val) {
    if (!addr) return false;
    __try {
        *reinterpret_cast<float*>(addr) = val;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

EngineUiString* Hook_HudPosFormatterInvoke(EngineUiString* outStr, void* /*capture*/, const float* valPtr) {
    outStr->size = 0;
    outStr->cap = 15;
    outStr->buf[0] = '\0';
    float v = valPtr ? *valPtr : 0.0f;
    if (std::fabs(v) < 0.05f) v = 0.0f; // avoid "-0.0"
    int n = std::snprintf(outStr->buf, sizeof(outStr->buf), "%.1f", v);
    if (n > 0) {
        outStr->size = static_cast<uint64_t>(std::min<int>(n, 15));
    }
    return outStr;
}

EngineUiString* Hook_HudScaleFormatterInvoke(EngineUiString* outStr, void* /*capture*/, const float* valPtr) {
    outStr->size = 0;
    outStr->cap = 15;
    outStr->buf[0] = '\0';
    float v = valPtr ? std::round(*valPtr) : 100.0f;
    int n = std::snprintf(outStr->buf, sizeof(outStr->buf), "%.0f%%", v);
    if (n > 0) {
        outStr->size = static_cast<uint64_t>(std::min<int>(n, 15));
    }
    return outStr;
}

bool SafeReadScreenInfoPanels(void* screen, void** outPanel, void** outLabel) {
    if (!screen || !outPanel || !outLabel) return false;
    __try {
        uintptr_t base = reinterpret_cast<uintptr_t>(screen);
        *outPanel = *reinterpret_cast<void* const*>(base + kOffScreenInfoPanelElem);
        *outLabel = *reinterpret_cast<void* const*>(base + kOffScreenInfoLabelElem);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        *outPanel = nullptr;
        *outLabel = nullptr;
        return false;
    }
}

bool SafeCallGetFocusNode(void* widget, void** outNode) {
    if (!widget || !outNode) return false;
    __try {
        auto** vt = *reinterpret_cast<void***>(widget);
        if (!vt || !vt[kVtableSlotGetFocusNode]) return false;
        *outNode = reinterpret_cast<FnGetFocusNode>(vt[kVtableSlotGetFocusNode])(widget);
        return *outNode != nullptr;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        *outNode = nullptr;
        return false;
    }
}

void SafeFocusAndScrollWidget(void* screen, void* widget, float scrollNorm) {
    if (!screen || !widget || g_exeBase == 0) return;

    if (scrollNorm >= 0.0f) {
        void* tabMgr = nullptr;
        void* scrollbarsRaw = nullptr;
        int32_t tabIdx = -1;
        if (SafeReadPtr(reinterpret_cast<uintptr_t>(screen) + kOffScreenTabMgr, &tabMgr) && tabMgr &&
            SafeReadI32(reinterpret_cast<uintptr_t>(tabMgr) + kOffTabMgrActiveTab, &tabIdx) &&
            tabIdx >= 0 && tabIdx < 8 &&
            SafeReadPtr(reinterpret_cast<uintptr_t>(screen) + kOffScreenScrollbars, &scrollbarsRaw) && scrollbarsRaw) {
            void* scrollbar = nullptr;
            if (SafeReadPtr(reinterpret_cast<uintptr_t>(scrollbarsRaw) + static_cast<uintptr_t>(tabIdx) * sizeof(void*), &scrollbar) && scrollbar) {
                reinterpret_cast<FnScrollbarSetValue>(g_exeBase + kRvaScrollbarSetValue)(scrollbar, scrollNorm, 1);
            }
        }
    }

    void* focusNode = nullptr;
    if (SafeCallGetFocusNode(widget, &focusNode) && focusNode) {
        reinterpret_cast<FnFocusWidget>(g_exeBase + kRvaFocusWidget)(focusNode);
    }
}

void BindCustomNavWrap(void* widget, NavWrapMode mode) {
    if (!widget || g_exeBase == 0) return;
    void* focusNode = nullptr;
    if (!SafeCallGetFocusNode(widget, &focusNode) || !focusNode) return;

    CmuiFunc navCb{};
    navCb.vtable = &g_customNavWrapVtable;
    navCb.capture[0] = static_cast<uint64_t>(mode);
    navCb.capture[1] = reinterpret_cast<uint64_t>(g_ui.currentScreen);
    reinterpret_cast<FnSetOnNavigate>(g_exeBase + kRvaFocusNodeSetOnNavigate)(focusNode, &navCb);
}

bool IsOsdTabActive(void* screen) {
    if (!screen || screen != g_ui.currentScreen) return false;
    void* tabMgr = nullptr;
    int32_t tabIdx = -1;
    if (SafeReadPtr(reinterpret_cast<uintptr_t>(screen) + kOffScreenTabMgr, &tabMgr) && tabMgr &&
        SafeReadI32(reinterpret_cast<uintptr_t>(tabMgr) + kOffTabMgrActiveTab, &tabIdx)) {
        return tabIdx == kTabIdxOsd;
    }
    return false;
}

bool ShouldShowHudLayoutPreview(void* screen) {
    return screen && screen == g_ui.currentScreen && !g_ui.inHudMotionSubmenu && IsOsdTabActive(screen);
}

int GetCurrentPreviewSlot() {
    if (g_ui.activeHudElemSubmenu >= 0 && g_ui.activeHudElemSubmenu < HUD_ELEM_COUNT) {
        return g_ui.activeHudElemSubmenu;
    }
    if (g_ui.hoveredHudElem >= 0 && g_ui.hoveredHudElem < HUD_ELEM_COUNT) {
        return g_ui.hoveredHudElem;
    }
    return -1;
}

void* GetActiveHudElemLastVisibleWidget() {
    if (g_ui.activeHudElemSubmenu == HUD_ELEM_TEAMMATE_INFO) {
        const auto tmMode = GetSettings().hudLayout.teammateInfoMode;
        if (tmMode != HUD_TEAMMATE_FLOATING) {
            if (tmMode != HUD_TEAMMATE_OFF && g_ui.hudLayoutDriverIconCombo) {
                return g_ui.hudLayoutDriverIconCombo;
            }
            if (g_ui.hudLayoutTeammateInfoCombo) {
                return g_ui.hudLayoutTeammateInfoCombo;
            }
        }
    }
    return !g_ui.hudElemSharedWidgets.empty() ? g_ui.hudElemSharedWidgets.back() : nullptr;
}

uint8_t Hook_CustomNavWrap(void* capture, const int32_t* pDirX, const int32_t* pDirY) {
    (void)pDirX;
    if (!capture || !pDirY) return 0;
    const auto* cap = reinterpret_cast<const uint64_t*>(capture);
    auto mode = static_cast<NavWrapMode>(cap[0]);
    void* screen = reinterpret_cast<void*>(cap[1]);
    if (!screen || screen != g_ui.currentScreen) return 0;

    int32_t dirY = *pDirY;
    switch (mode) {
    case NavWrapMode::OsdBottomDown:
        if (dirY == 1 && !g_ui.inHudMotionSubmenu && g_ui.activeHudElemSubmenu < 0 && !g_ui.osdWidgets.empty()) {
            SafeFocusAndScrollWidget(screen, g_ui.osdWidgets.front(), 0.0f);
            return 1;
        }
        break;
    case NavWrapMode::HudMotionBackUp:
        if (dirY == -1 && g_ui.inHudMotionSubmenu && !g_ui.hudMotionSubmenuWidgets.empty()) {
            SafeFocusAndScrollWidget(screen, g_ui.hudMotionSubmenuWidgets.back(), 1.0f);
            return 1;
        }
        break;
    case NavWrapMode::HudMotionTailDown:
        if (dirY == 1 && g_ui.inHudMotionSubmenu && !g_ui.hudMotionSubmenuWidgets.empty()) {
            SafeFocusAndScrollWidget(screen, g_ui.hudMotionSubmenuWidgets.front(), 0.0f);
            return 1;
        }
        break;
    case NavWrapMode::HudLayoutBackUp:
        if (dirY == -1 && g_ui.activeHudElemSubmenu >= 0) {
            if (void* lastW = GetActiveHudElemLastVisibleWidget()) {
                SafeFocusAndScrollWidget(screen, lastW, 1.0f);
                return 1;
            }
        }
        break;
    case NavWrapMode::GameplayBottomDown:
        if (dirY == 1 && !g_ui.inFovSubmenu && !g_ui.gameplayWidgets.empty()) {
            SafeFocusAndScrollWidget(screen, g_ui.gameplayWidgets.front(), 0.0f);
            return 1;
        }
        break;
    case NavWrapMode::FovBackUp:
        if (dirY == -1 && g_ui.inFovSubmenu && !g_ui.fovSubmenuWidgets.empty()) {
            SafeFocusAndScrollWidget(screen, g_ui.fovSubmenuWidgets.back(), 1.0f);
            return 1;
        }
        break;
    }
    return 0;
}

uint8_t Hook_SmartUpWrap(void* capture, const int32_t* pDirX, const int32_t* pDirY) {
    if (capture && pDirY && *pDirY == -1 && g_ui.currentScreen) {
        void* block = nullptr;
        void* screen = nullptr;
        void* origTarget = nullptr;
        if (SafeReadPtr(reinterpret_cast<uintptr_t>(capture), &block) && block &&
            SafeReadPtr(reinterpret_cast<uintptr_t>(block), &screen) && screen == g_ui.currentScreen &&
            SafeReadPtr(reinterpret_cast<uintptr_t>(block) + sizeof(void*), &origTarget)) {
            void* osdTailWidget = g_ui.hudLayoutResetBtn
                                      ? g_ui.hudLayoutResetBtn
                                      : (g_ui.hudMotionRollToggle
                                             ? g_ui.hudMotionRollToggle
                                             : g_ui.hudMotionSliders[HUD_MOTION_COUNT - 1]);
            if (origTarget == osdTailWidget) {
                if (!g_ui.inHudMotionSubmenu && g_ui.activeHudElemSubmenu < 0 && !g_ui.osdWidgets.empty()) {
                    SafeFocusAndScrollWidget(screen, g_ui.osdWidgets.back(), 1.0f);
                    return 1;
                }
                if (g_ui.inHudMotionSubmenu && !g_ui.hudMotionSubmenuWidgets.empty()) {
                    SafeFocusAndScrollWidget(screen, g_ui.hudMotionSubmenuWidgets.back(), 1.0f);
                    return 1;
                }
                if (g_ui.activeHudElemSubmenu >= 0) {
                    if (void* lastW = GetActiveHudElemLastVisibleWidget()) {
                        SafeFocusAndScrollWidget(screen, lastW, 1.0f);
                        return 1;
                    }
                }
            } else if (origTarget == g_ui.cameraSliders[CAM_COUNT - 1]) {
                if (!g_ui.inFovSubmenu && !g_ui.gameplayWidgets.empty()) {
                    SafeFocusAndScrollWidget(screen, g_ui.gameplayWidgets.back(), 1.0f);
                    return 1;
                }
                if (g_ui.inFovSubmenu && !g_ui.fovSubmenuWidgets.empty()) {
                    SafeFocusAndScrollWidget(screen, g_ui.fovSubmenuWidgets.back(), 1.0f);
                    return 1;
                }
            }
        }
    }
    return reinterpret_cast<FnOnNavigateInvoke>(g_exeBase + kRvaOrigSmartUpWrapInvoke)(capture, pDirX, pDirY);
}

uint8_t Hook_SmartDownWrap(void* capture, const int32_t* pDirX, const int32_t* pDirY) {
    if (capture && pDirY && *pDirY == 1 && g_ui.currentScreen) {
        void* block = nullptr;
        void* screen = nullptr;
        void* origTarget = nullptr;
        if (SafeReadPtr(reinterpret_cast<uintptr_t>(capture), &block) && block &&
            SafeReadPtr(reinterpret_cast<uintptr_t>(block), &screen) && screen == g_ui.currentScreen &&
            SafeReadPtr(reinterpret_cast<uintptr_t>(block) + sizeof(void*), &origTarget)) {
            if (!g_ui.osdWidgets.empty() && origTarget == g_ui.osdWidgets.front()) {
                if (g_ui.activeHudElemSubmenu >= 0 && !g_ui.hudElemSharedWidgets.empty()) {
                    SafeFocusAndScrollWidget(screen, g_ui.hudElemSharedWidgets.front(), 0.0f);
                    return 1;
                }
                if (g_ui.inHudMotionSubmenu && !g_ui.hudMotionSubmenuWidgets.empty()) {
                    SafeFocusAndScrollWidget(screen, g_ui.hudMotionSubmenuWidgets.front(), 0.0f);
                    return 1;
                }
                SafeFocusAndScrollWidget(screen, g_ui.osdWidgets.front(), 0.0f);
                return 1;
            }
            if (!g_ui.gameplayWidgets.empty() && origTarget == g_ui.gameplayWidgets.front()) {
                if (g_ui.inFovSubmenu && !g_ui.fovSubmenuWidgets.empty()) {
                    SafeFocusAndScrollWidget(screen, g_ui.fovSubmenuWidgets.front(), 0.0f);
                    return 1;
                }
                SafeFocusAndScrollWidget(screen, g_ui.gameplayWidgets.front(), 0.0f);
                return 1;
            }
        }
    }
    return reinterpret_cast<FnOnNavigateInvoke>(g_exeBase + kRvaOrigSmartDownWrapInvoke)(capture, pDirX, pDirY);
}

void RefreshHudLayoutPreview(void* screen, int selectedSlot, int editedSlot = -1, HudEditAxis axis = HUD_EDIT_AXIS_BOTH) {
    g_ui.previewCurrentlyShown = true;
    g_ui.lastPreviewAspect = GetHudViewportAspectRatio();
    UpdateHudLayoutPreview(screen, GetSettings().hudLayout, selectedSlot, editedSlot, axis);
}

void SetWidgetLabelText(void* widget, uintptr_t labelFieldOffset, const char* text) {
    if (!widget || !text || g_exeBase == 0) return;
    auto fnGetRoot = reinterpret_cast<FnGetRootElement>(g_exeBase + kRvaGetRootElement);
    auto fnSetText = reinterpret_cast<FnSetWidgetText>(g_exeBase + kRvaSetWidgetText);
    uint64_t rootBuf[8] = {};
    void** rootSlot = fnGetRoot(widget, reinterpret_cast<void**>(rootBuf));
    void* labelObj = nullptr;
    SafeReadPtr(reinterpret_cast<uintptr_t>(widget) + labelFieldOffset, &labelObj);
    if (rootSlot && *rootSlot && labelObj) {
        fnSetText(*rootSlot, labelObj, text);
    }
}

void MoveWidgetEntry(WidgetEntry& dst, WidgetEntry& src) {
    dst.widgetType = src.widgetType;
    dst.pad = src.pad;
    dst.factory.vtable = src.factory.vtable;
    std::memset(dst.factory.capture, 0, sizeof(dst.factory.capture));
    if (src.factory.vtable && src.factory.vtable->move) {
        reinterpret_cast<FnCaptureCopyMove>(src.factory.vtable->move)(dst.factory.capture, src.factory.capture);
    } else {
        std::memcpy(dst.factory.capture, src.factory.capture, sizeof(dst.factory.capture));
    }
    if (src.factory.vtable && src.factory.vtable->destroy) {
        reinterpret_cast<FnVoidCapture>(src.factory.vtable->destroy)(src.factory.capture);
    }
}

// previewTag values stored in Hook_CustomHoverInfo capture[4]:
//   -1         : leave HUD preview highlight unchanged
//   -2         : clear element highlight back to global overview on OSD tab
//   0..12      : highlight that HudElementSlot live in the OSD tab preview
constexpr int kPreviewHoverLeave = -1;
constexpr int kPreviewHoverOverview = -2;

void Hook_CustomHoverInfo(void* capture, const uint32_t* focusStatePtr) {
    if (!capture || !focusStatePtr || g_exeBase == 0) return;
    auto* cap = reinterpret_cast<const uint64_t*>(capture);
    void* screen = reinterpret_cast<void*>(cap[0]);
    const char* text = reinterpret_cast<const char*>(cap[1]);
    void* ctrl = reinterpret_cast<void*>(cap[2]);
    void* group = cap[3] ? reinterpret_cast<void*>(cap[3]) : ctrl;
    const int previewTag = static_cast<int>(static_cast<int64_t>(cap[4]));
    if (!screen) return;

    void* infoPanel = nullptr;
    void* infoLabel = nullptr;
    if (!SafeReadScreenInfoPanels(screen, &infoPanel, &infoLabel) || !infoPanel) return;

    auto fnVis = reinterpret_cast<FnUiSetBool>(g_exeBase + kRvaUiSetVisible);
    uint32_t state = *focusStatePtr;
    if (state == 0u) {
        ULONGLONG now = GetTickCount64();
        if (group != g_ui.lastHoverSoundGroup || (now - g_ui.lastHoverLeaveTick) > 30ULL) {
            reinterpret_cast<FnHoverStateCb>(g_exeBase + kRvaMenuHoverAnim)(capture, focusStatePtr);
        }
        g_ui.lastHoverSoundGroup = group;
        g_ui.activeCustomHoverCtrl = ctrl;
        if (infoLabel && text && text[0] != '\0') {
            auto** vt = *reinterpret_cast<void***>(infoLabel);
            if (vt && vt[7]) {
                reinterpret_cast<FnTextElemSetText>(vt[7])(infoLabel, text);
            }
        }
        fnVis(infoPanel, 1);

        if (g_ui.activeHudElemSubmenu < 0 && ShouldShowHudLayoutPreview(screen)) {
            if (previewTag >= 0 && previewTag < HUD_ELEM_COUNT) {
                if (g_ui.hoveredHudElem != previewTag || !g_ui.previewCurrentlyShown) {
                    g_ui.hoveredHudElem = previewTag;
                    g_ui.selectedHudElement = previewTag;
                    RefreshHudLayoutPreview(screen, previewTag);
                }
            } else if (previewTag == kPreviewHoverOverview) {
                if (g_ui.hoveredHudElem != -1 || !g_ui.previewCurrentlyShown) {
                    g_ui.hoveredHudElem = -1;
                    RefreshHudLayoutPreview(screen, -1);
                }
            }
        }
    } else if (state == 1u) {
        g_ui.lastHoverLeaveTick = GetTickCount64();
        if (g_ui.activeCustomHoverCtrl == nullptr || g_ui.activeCustomHoverCtrl == ctrl) {
            g_ui.activeCustomHoverCtrl = nullptr;
            fnVis(infoPanel, 0);
        }
    }
}

bool HasHoverCallbackSlot(void* ctrl) {
    if (!ctrl || g_exeBase == 0) return false;
    void* vtRaw = nullptr;
    if (!SafeReadPtr(reinterpret_cast<uintptr_t>(ctrl), &vtRaw) || !vtRaw) return false;
    void* setHoverFn = nullptr;
    if (!SafeReadPtr(reinterpret_cast<uintptr_t>(vtRaw) + kVtableSlotSetHoverCb * sizeof(void*), &setHoverFn)) {
        return false;
    }
    return reinterpret_cast<uintptr_t>(setHoverFn) == (g_exeBase + kRvaSetHoverCallback);
}

void BindCustomHoverInfo(void* screen, void* widget, const char* infoText,
                         void* groupWidget = nullptr, int previewTag = kPreviewHoverLeave) {
    if (!screen || !widget || !infoText || !HasHoverCallbackSlot(widget)) return;
    CmuiFunc hoverCb{};
    hoverCb.vtable = &g_customHoverInfoVtable;
    hoverCb.capture[0] = reinterpret_cast<uint64_t>(screen);
    hoverCb.capture[1] = reinterpret_cast<uint64_t>(infoText);
    hoverCb.capture[2] = reinterpret_cast<uint64_t>(widget);
    hoverCb.capture[3] = reinterpret_cast<uint64_t>(groupWidget ? groupWidget : widget);
    hoverCb.capture[4] = static_cast<uint64_t>(static_cast<int64_t>(previewTag));
    auto** vt = *reinterpret_cast<void***>(widget);
    if (vt && vt[kVtableSlotSetHoverCb]) {
        reinterpret_cast<FnSetHoverCallback>(vt[kVtableSlotSetHoverCb])(widget, &hoverCb);
    }
}

void BindSliderChildrenCustomHoverInfo(void* screen, void* slider, const char* infoText,
                                       int previewTag = kPreviewHoverLeave) {
    if (!screen || !slider || !infoText) return;
    void* prevArrow = nullptr;
    void* nextArrow = nullptr;
    void* track = nullptr;
    void* trackPrev = nullptr;
    void* trackNext = nullptr;

    SafeReadPtr(reinterpret_cast<uintptr_t>(slider) + kOffSliderPrevArrow, &prevArrow);
    SafeReadPtr(reinterpret_cast<uintptr_t>(slider) + kOffSliderNextArrow, &nextArrow);
    SafeReadPtr(reinterpret_cast<uintptr_t>(slider) + kOffSliderTrack, &track);
    if (track) {
        SafeReadPtr(reinterpret_cast<uintptr_t>(track) + kOffSliderPrevArrow, &trackPrev);
        SafeReadPtr(reinterpret_cast<uintptr_t>(track) + kOffSliderNextArrow, &trackNext);
    }

    void* children[] = { prevArrow, nextArrow, track, trackPrev, trackNext };
    for (int i = 0; i < 5; ++i) {
        void* child = children[i];
        if (!child || child == slider) continue;
        bool dup = false;
        for (int j = 0; j < i; ++j) {
            if (children[j] == child) {
                dup = true;
                break;
            }
        }
        if (!dup && HasHoverCallbackSlot(child)) {
            BindCustomHoverInfo(screen, child, infoText, slider, previewTag);
        }
    }
}

void SetRowVisibleAndEnabledState(void* rowElem, bool visible, bool enabled) {
    if (!rowElem) return;
    auto fnVis = reinterpret_cast<FnUiSetBool>(g_exeBase + kRvaUiSetVisible);
    auto fnEn = reinterpret_cast<FnUiSetBool>(g_exeBase + kRvaUiSetEnabled);
    fnVis(rowElem, visible ? 1 : 0);
    fnEn(rowElem, enabled ? 1 : 0);
}

void SetRowVisibleAndEnabled(void* rowElem, bool show) {
    SetRowVisibleAndEnabledState(rowElem, show, show);
}

void SnapshotSavedFovs() {
    const auto& cfg = GetSettings();
    for (int i = 0; i < CAM_COUNT; ++i) {
        g_ui.savedFovDeg[i] = (cfg.cameraFovDeg[i] > 0.0f)
                                  ? cfg.cameraFovDeg[i]
                                  : kCameraSlots[i].sliderDefaultDeg;
    }
    for (int i = 0; i < HUD_MOTION_COUNT; ++i) {
        g_ui.savedHudMotion[i] = cfg.hudMotion[i];
    }
    g_ui.savedHudMotionRoll = cfg.hudMotionRoll;
    g_ui.savedHudCurveMode = cfg.hudCurveMode;
    g_ui.savedHudCurveStrengthPct = cfg.hudCurveStrengthPct;
    g_ui.savedHudLayout = cfg.hudLayout;
    g_ui.savedPauseWhileUnfocused = cfg.pauseWhileUnfocused;
    g_ui.savedAutosaveSettings = cfg.autosaveSettings;
    g_ui.savedCollisionFixPreset = cfg.collisionFix.preset;
}

bool HudElementLayoutDiffers(const HudElementLayout& a, const HudElementLayout& b) {
    if (a.customized != b.customized) return true;
    if (!a.customized) return false;
    return (a.anchor != b.anchor) ||
           (a.align != b.align) ||
           (a.mirror != b.mirror) ||
           (std::fabs(a.x - b.x) >= 0.05f) ||
           (std::fabs(a.y - b.y) >= 0.05f) ||
           (std::fabs(a.scalePct - b.scalePct) >= 0.5f);
}

bool HasHudLayoutUnsavedChanges() {
    const auto& cur = GetSettings().hudLayout;
    const auto& sav = g_ui.savedHudLayout;
    if (cur.enabled != sav.enabled) return true;
    if (std::fabs(cur.globalScalePct - sav.globalScalePct) >= 0.5f) return true;
    if (std::fabs(cur.safeZoneWidthPct - sav.safeZoneWidthPct) >= 0.5f) return true;
    if (std::fabs(cur.safeZoneHeightPct - sav.safeZoneHeightPct) >= 0.5f) return true;
    if (std::fabs(cur.minimapRadiusPct - sav.minimapRadiusPct) >= 0.5f) return true;
    if (std::fabs(cur.minimapIconSizePct - sav.minimapIconSizePct) >= 0.5f) return true;
    if (cur.minimapIconAutoScale != sav.minimapIconAutoScale) return true;
    if (cur.minimapType != sav.minimapType) return true;
    if (cur.minimapAutoRotate != sav.minimapAutoRotate) return true;
    if (std::fabs(cur.minimapBgOpacityPct - sav.minimapBgOpacityPct) >= 0.5f) return true;
    if (cur.preventOverlap != sav.preventOverlap) return true;
    if (cur.previewMode != sav.previewMode) return true;
    if (cur.teammateInfoMode != sav.teammateInfoMode) return true;
    if (cur.driverIconMode != sav.driverIconMode) return true;
    for (int i = 0; i < HUD_ELEM_COUNT; ++i) {
        if (HudElementLayoutDiffers(cur.elements[i], sav.elements[i])) return true;
    }
    return false;
}

uint8_t TimingAlignToComboIdx(HudContentAlign a) {
    switch (a) {
        case HUD_ALIGN_AUTO:        return 0u;
        case HUD_ALIGN_LEFT:        return 1u;
        case HUD_ALIGN_CENTER:      return 2u;
        case HUD_ALIGN_CENTER_LINE: return 3u;
        case HUD_ALIGN_RIGHT:       return 4u;
        default:                    return 0u;
    }
}

HudContentAlign ComboIdxToTimingAlign(uint8_t idx) {
    switch (idx) {
        case 0u: return HUD_ALIGN_AUTO;
        case 1u: return HUD_ALIGN_LEFT;
        case 2u: return HUD_ALIGN_CENTER;
        case 3u: return HUD_ALIGN_CENTER_LINE;
        case 4u: return HUD_ALIGN_RIGHT;
        default: return HUD_ALIGN_AUTO;
    }
}

void RefreshHudCurveStrengthRowVisibility() {
    if (!g_ui.hudCurveStrengthRow) return;
    const bool show = !g_ui.inHudMotionSubmenu &&
                      g_ui.activeHudElemSubmenu < 0 &&
                      GetSettings().hudCurveMode != HUD_CURVE_OFF;
    SetRowVisibleAndEnabled(g_ui.hudCurveStrengthRow, show);
}

void HideConditionalHudElemRows() {
    void* const condRows[] = {
        g_ui.hudLayoutAlignRow,
        g_ui.hudLayoutTimingAlignRow,
        g_ui.hudLayoutMirrorRow,
        g_ui.hudLayoutTeammateInfoRow,
        g_ui.hudLayoutDriverIconRow,
        g_ui.hudLayoutMinimapTypeRow,
        g_ui.hudLayoutMinimapAutoRotateRow,
        g_ui.hudLayoutMinimapBgOpacityRow,
        g_ui.hudLayoutMinimapRadiusRow,
        g_ui.hudLayoutMinimapIconSizeRow,
        g_ui.hudLayoutMinimapIconAutoScaleRow,
    };
    for (void* row : condRows) {
        if (row) SetRowVisibleAndEnabled(row, false);
    }
}

void RefreshActiveHudElemSubmenuVisibility() {
    const auto& hl = GetSettings().hudLayout;
    const bool isFloating = (hl.teammateInfoMode == HUD_TEAMMATE_FLOATING);
    if (g_ui.activeHudElemSubmenu >= 0) {
        const int slot = g_ui.activeHudElemSubmenu;
        const bool isProximity = (slot == HUD_ELEM_PROXIMITY);
        const bool showElemPosRows = !isProximity && ((slot != HUD_ELEM_TEAMMATE_INFO) || isFloating);
        const bool showScaleAndReset = isProximity || ((slot != HUD_ELEM_TEAMMATE_INFO) || isFloating);
        for (void* row : g_ui.hudElemSharedRows) {
            if (row == g_ui.hudLayoutBackRow) {
                SetRowVisibleAndEnabled(row, true);
            } else if (row == g_ui.hudLayoutElemScaleRow || row == g_ui.hudLayoutResetRow) {
                SetRowVisibleAndEnabled(row, showScaleAndReset);
            } else {
                SetRowVisibleAndEnabled(row, showElemPosRows);
            }
        }
        const HudSlotAlignKind ak = GetHudSlotAlignKind(slot);
        if (g_ui.hudLayoutAlignRow) {
            SetRowVisibleAndEnabled(g_ui.hudLayoutAlignRow, showElemPosRows && ak == HUD_ALIGN_KIND_ALIGN);
        }
        if (g_ui.hudLayoutTimingAlignRow) {
            SetRowVisibleAndEnabled(g_ui.hudLayoutTimingAlignRow, showElemPosRows && ak == HUD_ALIGN_KIND_TIMING);
        }
        if (g_ui.hudLayoutMirrorRow) {
            SetRowVisibleAndEnabled(g_ui.hudLayoutMirrorRow, showElemPosRows && ak == HUD_ALIGN_KIND_MIRROR);
        }
        if (g_ui.hudLayoutTeammateInfoRow) {
            const bool showTmMode = (slot == HUD_ELEM_RACE_POSITIONS ||
                                     slot == HUD_ELEM_TEAMMATE_CONTROLS ||
                                     slot == HUD_ELEM_TEAMMATE_INFO);
            SetRowVisibleAndEnabled(g_ui.hudLayoutTeammateInfoRow, showTmMode);
        }
        if (g_ui.hudLayoutDriverIconRow) {
            const bool showDrvIcon = (slot == HUD_ELEM_RACE_POSITIONS) ||
                                     (slot == HUD_ELEM_TEAMMATE_INFO && hl.teammateInfoMode != HUD_TEAMMATE_OFF);
            SetRowVisibleAndEnabled(g_ui.hudLayoutDriverIconRow, showDrvIcon);
        }
        const bool isMinimap = (slot == HUD_ELEM_MINIMAP);
        const bool isFullView = (hl.minimapType == HUD_MINIMAP_TYPE_FULL_VIEW);
        if (g_ui.hudLayoutMinimapTypeRow) {
            SetRowVisibleAndEnabled(g_ui.hudLayoutMinimapTypeRow, isMinimap);
        }
        if (g_ui.hudLayoutMinimapAutoRotateRow) {
            SetRowVisibleAndEnabledState(g_ui.hudLayoutMinimapAutoRotateRow, isMinimap, isMinimap && !isFullView);
        }
        if (g_ui.hudLayoutMinimapBgOpacityRow) {
            SetRowVisibleAndEnabled(g_ui.hudLayoutMinimapBgOpacityRow, isMinimap);
        }
        if (g_ui.hudLayoutMinimapRadiusRow) {
            SetRowVisibleAndEnabled(g_ui.hudLayoutMinimapRadiusRow, isMinimap && !isFullView);
        }
        if (g_ui.hudLayoutMinimapIconSizeRow) {
            SetRowVisibleAndEnabled(g_ui.hudLayoutMinimapIconSizeRow, isMinimap);
        }
        if (g_ui.hudLayoutMinimapIconAutoScaleRow) {
            SetRowVisibleAndEnabled(g_ui.hudLayoutMinimapIconAutoScaleRow, isMinimap);
        }
    }
}

void UpdateHudLayoutChangedDots() {
    if (g_exeBase == 0) return;
    auto fnDot = reinterpret_cast<FnUiSetBool>(g_exeBase + kRvaSetChangedOptionVis);
    const auto& cur = GetSettings().hudLayout;
    const auto& sav = g_ui.savedHudLayout;
    const int slot = std::clamp(g_ui.selectedHudElement, 0, HUD_ELEM_COUNT - 1);
    const auto& curEl = cur.elements[slot];
    const auto& savEl = sav.elements[slot];

    if (g_ui.hudLayoutEnabledToggle) {
        fnDot(g_ui.hudLayoutEnabledToggle, (cur.enabled != sav.enabled) ? 1 : 0);
    }
    if (g_ui.hudLayoutGlobalScaleSlider) {
        fnDot(g_ui.hudLayoutGlobalScaleSlider, (std::fabs(cur.globalScalePct - sav.globalScalePct) >= 0.5f) ? 1 : 0);
    }
    if (g_ui.hudLayoutSafeWidthSlider) {
        fnDot(g_ui.hudLayoutSafeWidthSlider, (std::fabs(cur.safeZoneWidthPct - sav.safeZoneWidthPct) >= 0.5f) ? 1 : 0);
    }
    if (g_ui.hudLayoutSafeHeightSlider) {
        fnDot(g_ui.hudLayoutSafeHeightSlider, (std::fabs(cur.safeZoneHeightPct - sav.safeZoneHeightPct) >= 0.5f) ? 1 : 0);
    }
    if (g_ui.hudLayoutOverlapToggle) {
        fnDot(g_ui.hudLayoutOverlapToggle, (cur.preventOverlap != sav.preventOverlap) ? 1 : 0);
    }
    if (g_ui.hudLayoutPreviewCombo) {
        fnDot(g_ui.hudLayoutPreviewCombo, (cur.previewMode != sav.previewMode) ? 1 : 0);
    }
    if (g_ui.hudLayoutAnchorCombo) {
        bool diff = (curEl.customized != savEl.customized) || (curEl.anchor != savEl.anchor);
        fnDot(g_ui.hudLayoutAnchorCombo, diff ? 1 : 0);
    }
    if (g_ui.hudLayoutAlignCombo) {
        bool diff = (curEl.customized != savEl.customized) || (curEl.align != savEl.align);
        fnDot(g_ui.hudLayoutAlignCombo, diff ? 1 : 0);
    }
    if (g_ui.hudLayoutTimingAlignCombo) {
        bool diff = (curEl.customized != savEl.customized) || (curEl.align != savEl.align);
        fnDot(g_ui.hudLayoutTimingAlignCombo, diff ? 1 : 0);
    }
    if (g_ui.hudLayoutMirrorCombo) {
        bool diff = (curEl.customized != savEl.customized) || (curEl.mirror != savEl.mirror);
        fnDot(g_ui.hudLayoutMirrorCombo, diff ? 1 : 0);
    }
    if (g_ui.hudLayoutTeammateInfoCombo) {
        fnDot(g_ui.hudLayoutTeammateInfoCombo, (cur.teammateInfoMode != sav.teammateInfoMode) ? 1 : 0);
    }
    if (g_ui.hudLayoutDriverIconCombo) {
        fnDot(g_ui.hudLayoutDriverIconCombo, (cur.driverIconMode != sav.driverIconMode) ? 1 : 0);
    }
    if (g_ui.hudLayoutPosXSlider) {
        bool diff = (curEl.customized != savEl.customized) || (std::fabs(curEl.x - savEl.x) >= 0.05f);
        fnDot(g_ui.hudLayoutPosXSlider, diff ? 1 : 0);
    }
    if (g_ui.hudLayoutPosYSlider) {
        bool diff = (curEl.customized != savEl.customized) || (std::fabs(curEl.y - savEl.y) >= 0.05f);
        fnDot(g_ui.hudLayoutPosYSlider, diff ? 1 : 0);
    }
    if (g_ui.hudLayoutElemScaleSlider) {
        bool diff = (curEl.customized != savEl.customized) || (std::fabs(curEl.scalePct - savEl.scalePct) >= 0.5f);
        fnDot(g_ui.hudLayoutElemScaleSlider, diff ? 1 : 0);
    }
    if (g_ui.hudLayoutMinimapRadiusSlider) {
        fnDot(g_ui.hudLayoutMinimapRadiusSlider, (std::fabs(cur.minimapRadiusPct - sav.minimapRadiusPct) >= 0.5f) ? 1 : 0);
    }
    if (g_ui.hudLayoutMinimapIconSizeSlider) {
        fnDot(g_ui.hudLayoutMinimapIconSizeSlider, (std::fabs(cur.minimapIconSizePct - sav.minimapIconSizePct) >= 0.5f) ? 1 : 0);
    }
    if (g_ui.hudLayoutMinimapIconAutoScaleToggle) {
        fnDot(g_ui.hudLayoutMinimapIconAutoScaleToggle, (cur.minimapIconAutoScale != sav.minimapIconAutoScale) ? 1 : 0);
    }
    if (g_ui.hudLayoutMinimapTypeCombo) {
        fnDot(g_ui.hudLayoutMinimapTypeCombo, (cur.minimapType != sav.minimapType) ? 1 : 0);
    }
    if (g_ui.hudLayoutMinimapAutoRotateToggle) {
        fnDot(g_ui.hudLayoutMinimapAutoRotateToggle, (cur.minimapAutoRotate != sav.minimapAutoRotate) ? 1 : 0);
    }
    if (g_ui.hudLayoutMinimapBgOpacitySlider) {
        fnDot(g_ui.hudLayoutMinimapBgOpacitySlider, (std::fabs(cur.minimapBgOpacityPct - sav.minimapBgOpacityPct) >= 0.5f) ? 1 : 0);
    }
    if (g_ui.hudCurveCombo) {
        fnDot(g_ui.hudCurveCombo, (GetSettings().hudCurveMode != g_ui.savedHudCurveMode) ? 1 : 0);
    }
    if (g_ui.hudCurveStrengthSlider) {
        fnDot(g_ui.hudCurveStrengthSlider, (std::fabs(GetSettings().hudCurveStrengthPct - g_ui.savedHudCurveStrengthPct) >= 0.5f) ? 1 : 0);
    }
}

void SyncHudLayoutControlsFromSettings(bool refreshPreview, int editedSlot = -1, HudEditAxis editedAxis = HUD_EDIT_AXIS_BOTH) {
    if (g_exeBase == 0) return;
    auto fnSetSlider = reinterpret_cast<FnSetSliderValue>(g_exeBase + kRvaSetSliderValue);
    auto fnSetCombo  = reinterpret_cast<FnSetToggleValue>(g_exeBase + kRvaSetToggleValue);

    auto& hl = GetSettings().hudLayout;
    const int slot = std::clamp(g_ui.selectedHudElement, 0, HUD_ELEM_COUNT - 1);
    const auto& el = hl.elements[slot];
    const float aspect = GetHudViewportAspectRatio();

    float minX = 0.0f, maxX = 178.0f, minY = 0.0f, maxY = 100.0f;
    GetHudElementSliderBounds(hl, slot, aspect, &minX, &maxX, &minY, &maxY);

    g_ui.suppressLayoutCb = true;
    if (g_ui.hudLayoutEnabledToggle) {
        fnSetCombo(g_ui.hudLayoutEnabledToggle, hl.enabled ? 1u : 0u);
    }
    if (g_ui.hudLayoutGlobalScaleSlider) {
        fnSetSlider(g_ui.hudLayoutGlobalScaleSlider, hl.globalScalePct);
    }
    if (g_ui.hudLayoutSafeWidthSlider) {
        fnSetSlider(g_ui.hudLayoutSafeWidthSlider, hl.safeZoneWidthPct);
    }
    if (g_ui.hudLayoutSafeHeightSlider) {
        fnSetSlider(g_ui.hudLayoutSafeHeightSlider, hl.safeZoneHeightPct);
    }
    if (g_ui.hudLayoutOverlapToggle) {
        fnSetCombo(g_ui.hudLayoutOverlapToggle, hl.preventOverlap ? 1u : 0u);
    }
    if (g_ui.hudLayoutPreviewCombo) {
        fnSetCombo(g_ui.hudLayoutPreviewCombo, static_cast<uint8_t>(hl.previewMode));
    }
    if (g_ui.hudLayoutAnchorCombo) {
        fnSetCombo(g_ui.hudLayoutAnchorCombo, static_cast<uint8_t>(el.anchor));
    }
    if (g_ui.hudLayoutAlignCombo) {
        uint8_t aVal = (el.align == HUD_ALIGN_CENTER_LINE) ? static_cast<uint8_t>(HUD_ALIGN_CENTER) : static_cast<uint8_t>(el.align);
        fnSetCombo(g_ui.hudLayoutAlignCombo, aVal);
    }
    if (g_ui.hudLayoutTimingAlignCombo) {
        fnSetCombo(g_ui.hudLayoutTimingAlignCombo, TimingAlignToComboIdx(el.align));
    }
    if (g_ui.hudLayoutMirrorCombo) {
        fnSetCombo(g_ui.hudLayoutMirrorCombo, static_cast<uint8_t>(el.mirror));
    }
    if (g_ui.hudLayoutTeammateInfoCombo) {
        fnSetCombo(g_ui.hudLayoutTeammateInfoCombo, static_cast<uint8_t>(hl.teammateInfoMode));
    }
    if (g_ui.hudLayoutDriverIconCombo) {
        fnSetCombo(g_ui.hudLayoutDriverIconCombo, static_cast<uint8_t>(hl.driverIconMode));
    }
    if (g_ui.hudLayoutPosXSlider) {
        SafeWriteFloat(reinterpret_cast<uintptr_t>(g_ui.hudLayoutPosXSlider) + kOffSliderMinVal, minX);
        SafeWriteFloat(reinterpret_cast<uintptr_t>(g_ui.hudLayoutPosXSlider) + kOffSliderMaxVal, maxX);
        float vx = std::clamp(el.x, minX, maxX);
        fnSetSlider(g_ui.hudLayoutPosXSlider, vx);
    }
    if (g_ui.hudLayoutPosYSlider) {
        SafeWriteFloat(reinterpret_cast<uintptr_t>(g_ui.hudLayoutPosYSlider) + kOffSliderMinVal, minY);
        SafeWriteFloat(reinterpret_cast<uintptr_t>(g_ui.hudLayoutPosYSlider) + kOffSliderMaxVal, maxY);
        float vy = std::clamp(el.y, minY, maxY);
        fnSetSlider(g_ui.hudLayoutPosYSlider, vy);
    }
    if (g_ui.hudLayoutElemScaleSlider) {
        fnSetSlider(g_ui.hudLayoutElemScaleSlider, el.scalePct);
    }
    if (g_ui.hudLayoutMinimapRadiusSlider) {
        fnSetSlider(g_ui.hudLayoutMinimapRadiusSlider, hl.minimapRadiusPct);
    }
    if (g_ui.hudLayoutMinimapIconSizeSlider) {
        fnSetSlider(g_ui.hudLayoutMinimapIconSizeSlider, hl.minimapIconSizePct);
    }
    if (g_ui.hudLayoutMinimapIconAutoScaleToggle) {
        fnSetCombo(g_ui.hudLayoutMinimapIconAutoScaleToggle, hl.minimapIconAutoScale ? 1u : 0u);
    }
    if (g_ui.hudLayoutMinimapTypeCombo) {
        fnSetCombo(g_ui.hudLayoutMinimapTypeCombo, static_cast<uint8_t>(hl.minimapType));
    }
    if (g_ui.hudLayoutMinimapAutoRotateToggle) {
        fnSetCombo(g_ui.hudLayoutMinimapAutoRotateToggle, hl.minimapAutoRotate ? 1u : 0u);
    }
    if (g_ui.hudLayoutMinimapBgOpacitySlider) {
        fnSetSlider(g_ui.hudLayoutMinimapBgOpacitySlider, hl.minimapBgOpacityPct);
    }
    if (g_ui.hudCurveCombo) {
        fnSetCombo(g_ui.hudCurveCombo, static_cast<uint8_t>(GetSettings().hudCurveMode));
    }
    if (g_ui.hudCurveStrengthSlider) {
        fnSetSlider(g_ui.hudCurveStrengthSlider, GetSettings().hudCurveStrengthPct);
    }
    g_ui.suppressLayoutCb = false;

    UpdateHudLayoutChangedDots();
    RefreshActiveHudElemSubmenuVisibility();
    RefreshHudCurveStrengthRowVisibility();

    if (refreshPreview && ShouldShowHudLayoutPreview(g_ui.currentScreen)) {
        RefreshHudLayoutPreview(g_ui.currentScreen, GetCurrentPreviewSlot(), editedSlot, editedAxis);
    }
}

void RevertUnsavedHudLayoutChanges() {
    GetSettings().hudLayout = g_ui.savedHudLayout;
    NotifyHudLayoutChanged(-1, HUD_EDIT_AXIS_BOTH);
}

void UpdateSliderChangedDot(int slot, float curDeg) {
    if (slot < 0 || slot >= CAM_COUNT || !g_ui.cameraSliders[slot] || g_exeBase == 0) return;
    bool changed = std::fabs(curDeg - g_ui.savedFovDeg[slot]) >= 0.25f;
    reinterpret_cast<FnUiSetBool>(g_exeBase + kRvaSetChangedOptionVis)(
        g_ui.cameraSliders[slot], changed ? 1 : 0);
}

void UpdateHudMotionChangedDot(int slot, float curVal) {
    if (slot < 0 || slot >= HUD_MOTION_COUNT || !g_ui.hudMotionSliders[slot] || g_exeBase == 0) return;
    bool changed = std::fabs(curVal - g_ui.savedHudMotion[slot]) >= 0.25f;
    reinterpret_cast<FnUiSetBool>(g_exeBase + kRvaSetChangedOptionVis)(
        g_ui.hudMotionSliders[slot], changed ? 1 : 0);
}

void UpdateHudMotionRollDot(bool curVal) {
    if (!g_ui.hudMotionRollToggle || g_exeBase == 0) return;
    bool changed = (curVal != g_ui.savedHudMotionRoll);
    reinterpret_cast<FnUiSetBool>(g_exeBase + kRvaSetChangedOptionVis)(
        g_ui.hudMotionRollToggle, changed ? 1 : 0);
}

void UpdatePauseWhileUnfocusedDot(bool curVal) {
    if (!g_ui.pauseWhileUnfocusedToggle || g_exeBase == 0) return;
    bool changed = (curVal != g_ui.savedPauseWhileUnfocused);
    reinterpret_cast<FnUiSetBool>(g_exeBase + kRvaSetChangedOptionVis)(
        g_ui.pauseWhileUnfocusedToggle, changed ? 1 : 0);
}

void UpdateAutosaveSettingsDot(bool curVal) {
    if (!g_ui.autosaveSettingsToggle || g_exeBase == 0) return;
    bool changed = (curVal != g_ui.savedAutosaveSettings);
    reinterpret_cast<FnUiSetBool>(g_exeBase + kRvaSetChangedOptionVis)(
        g_ui.autosaveSettingsToggle, changed ? 1 : 0);
}

void UpdateCollisionFixDot(CollisionFixPreset curVal) {
    if (!g_ui.collisionFixCombo || g_exeBase == 0) return;
    bool changed = (curVal != g_ui.savedCollisionFixPreset);
    reinterpret_cast<FnUiSetBool>(g_exeBase + kRvaSetChangedOptionVis)(
        g_ui.collisionFixCombo, changed ? 1 : 0);
}

void SyncSlidersFromSettings() {
    auto fnSetVal = reinterpret_cast<FnSetSliderValue>(g_exeBase + kRvaSetSliderValue);
    auto fnSetToggle = reinterpret_cast<FnSetToggleValue>(g_exeBase + kRvaSetToggleValue);
    const auto& cfg = GetSettings();
    g_ui.suppressSliderCb = true;
    for (int i = 0; i < CAM_COUNT; ++i) {
        if (g_ui.cameraSliders[i] != nullptr) {
            float deg = (cfg.cameraFovDeg[i] > 0.0f) ? cfg.cameraFovDeg[i] : kCameraSlots[i].sliderDefaultDeg;
            fnSetVal(g_ui.cameraSliders[i], deg / 100.0f);
            UpdateSliderChangedDot(i, deg);
        }
    }
    for (int i = 0; i < HUD_MOTION_COUNT; ++i) {
        if (g_ui.hudMotionSliders[i] != nullptr) {
            float val = cfg.hudMotion[i];
            fnSetVal(g_ui.hudMotionSliders[i], val / 100.0f);
            UpdateHudMotionChangedDot(i, val);
        }
    }
    g_ui.suppressSliderCb = false;

    if (g_ui.hudMotionRollToggle != nullptr) {
        g_ui.suppressToggleCb = true;
        fnSetToggle(g_ui.hudMotionRollToggle, cfg.hudMotionRoll ? 1 : 0);
        g_ui.suppressToggleCb = false;
        UpdateHudMotionRollDot(cfg.hudMotionRoll);
    }

    if (g_ui.pauseWhileUnfocusedToggle != nullptr) {
        g_ui.suppressLayoutCb = true;
        fnSetToggle(g_ui.pauseWhileUnfocusedToggle, cfg.pauseWhileUnfocused ? 1 : 0);
        g_ui.suppressLayoutCb = false;
        UpdatePauseWhileUnfocusedDot(cfg.pauseWhileUnfocused);
    }

    if (g_ui.autosaveSettingsToggle != nullptr) {
        g_ui.suppressLayoutCb = true;
        fnSetToggle(g_ui.autosaveSettingsToggle, cfg.autosaveSettings ? 1 : 0);
        g_ui.suppressLayoutCb = false;
        UpdateAutosaveSettingsDot(cfg.autosaveSettings);
    }

    if (g_ui.collisionFixCombo != nullptr) {
        g_ui.suppressLayoutCb = true;
        fnSetToggle(g_ui.collisionFixCombo, static_cast<uint8_t>(cfg.collisionFix.preset));
        g_ui.suppressLayoutCb = false;
        UpdateCollisionFixDot(cfg.collisionFix.preset);
    }

    SyncHudLayoutControlsFromSettings(ShouldShowHudLayoutPreview(g_ui.currentScreen));
}

void RevertUnsavedHudMotionChanges() {
    auto& cfg = GetSettings();
    for (int i = 0; i < HUD_MOTION_COUNT; ++i) {
        cfg.hudMotion[i] = g_ui.savedHudMotion[i];
    }
    cfg.hudMotionRoll = g_ui.savedHudMotionRoll;
    SyncHudMotionAtomicsFromSettings();
    cfg.hudCurveMode = g_ui.savedHudCurveMode;
    cfg.hudCurveStrengthPct = g_ui.savedHudCurveStrengthPct;
    SyncHudCurveAtomicsFromSettings();
}

bool HasVanillaUnsavedChanges(void* screen) {
    if (!screen || g_exeBase == 0) return false;
    return reinterpret_cast<FnHasVanillaChanges>(g_exeBase + kRvaHasVanillaChanges)(screen) != 0;
}

bool HasCustomUnsavedChanges() {
    if (HasHudLayoutUnsavedChanges()) {
        return true;
    }
    const auto& cfg = GetSettings();
    if (cfg.hudCurveMode != g_ui.savedHudCurveMode ||
        std::fabs(cfg.hudCurveStrengthPct - g_ui.savedHudCurveStrengthPct) >= 0.5f) {
        return true;
    }
    if (cfg.hudMotionRoll != g_ui.savedHudMotionRoll) {
        return true;
    }
    if (cfg.pauseWhileUnfocused != g_ui.savedPauseWhileUnfocused) {
        return true;
    }
    if (cfg.autosaveSettings != g_ui.savedAutosaveSettings) {
        return true;
    }
    if (cfg.collisionFix.preset != g_ui.savedCollisionFixPreset) {
        return true;
    }
    for (int i = 0; i < HUD_MOTION_COUNT; ++i) {
        if (std::fabs(cfg.hudMotion[i] - g_ui.savedHudMotion[i]) >= 0.25f) {
            return true;
        }
    }
    for (int i = 0; i < CAM_COUNT; ++i) {
        float curDeg = (cfg.cameraFovDeg[i] > 0.0f) ? cfg.cameraFovDeg[i] : kCameraSlots[i].sliderDefaultDeg;
        if (std::fabs(curDeg - g_ui.savedFovDeg[i]) >= 0.25f) {
            return true;
        }
    }
    return false;
}

void RefreshApplyButtonVisibility(void* screen) {
    if (!screen || g_exeBase == 0) return;
    void* applyPrompt = nullptr;
    if (!SafeReadPtr(reinterpret_cast<uintptr_t>(screen) + kOffScreenApplyPrompt, &applyPrompt) || !applyPrompt) return;
    bool showApply = HasVanillaUnsavedChanges(screen) || HasCustomUnsavedChanges();
    reinterpret_cast<FnUiSetBool>(g_exeBase + kRvaSetPromptVisible)(applyPrompt, showApply ? 1 : 0);
}

void SetFovSubmenuOpen(bool open) {
    if (g_ui.inFovSubmenu == open) return;
    if (open) {
        CloseOptionsComboDropdown(g_ui.currentScreen);
    }
    g_ui.inFovSubmenu = open;
    LogInfo("[Menu] Field of View sub-menu -> %s (gameplayRows=%zu, fovRows=%zu)",
            open ? "OPEN" : "CLOSED",
            g_ui.gameplayRows.size(),
            g_ui.fovSubmenuRows.size());

    if (open) {
        SyncSlidersFromSettings();
    }

    for (void* row : g_ui.gameplayRows) {
        SetRowVisibleAndEnabled(row, !open);
    }
    for (void* row : g_ui.fovSubmenuRows) {
        SetRowVisibleAndEnabled(row, open);
    }
    g_ui.activeCustomHoverCtrl = nullptr;
    RefreshApplyButtonVisibility(g_ui.currentScreen);
    SafeFocusAndScrollWidget(g_ui.currentScreen, open ? g_ui.fovBackBtn : g_ui.fovSubmenuBtn, open ? 0.0f : -1.0f);
}

void SetHudMotionSubmenuOpen(bool open) {
    if (g_ui.inHudMotionSubmenu == open) return;
    CloseOptionsComboDropdown(g_ui.currentScreen);
    if (open && g_ui.activeHudElemSubmenu >= 0) {
        g_ui.activeHudElemSubmenu = -1;
        for (void* row : g_ui.hudElemSharedRows) {
            SetRowVisibleAndEnabled(row, false);
        }
        for (int i = 0; i < HUD_ELEM_COUNT; ++i) {
            if (g_ui.hudElemVanillaToggleRow[i]) {
                SetRowVisibleAndEnabled(g_ui.hudElemVanillaToggleRow[i], false);
            }
        }
        HideConditionalHudElemRows();
    }
    g_ui.inHudMotionSubmenu = open;
    LogInfo("[Menu] HUD Motion sub-menu -> %s (osdRows=%zu, hudMotionRows=%zu)",
            open ? "OPEN" : "CLOSED",
            g_ui.osdRows.size(),
            g_ui.hudMotionSubmenuRows.size());

    if (open) {
        SyncSlidersFromSettings();
    }

    for (void* row : g_ui.osdRows) {
        SetRowVisibleAndEnabled(row, !open);
    }
    for (void* row : g_ui.hudMotionSubmenuRows) {
        SetRowVisibleAndEnabled(row, open);
    }
    RefreshHudCurveStrengthRowVisibility();
    g_ui.activeCustomHoverCtrl = nullptr;
    RefreshApplyButtonVisibility(g_ui.currentScreen);

    if (open) {
        HideHudLayoutPreview();
        g_ui.previewCurrentlyShown = false;
    } else if (ShouldShowHudLayoutPreview(g_ui.currentScreen)) {
        g_ui.hoveredHudElem = -1;
        RefreshHudLayoutPreview(g_ui.currentScreen, -1);
    }

    SafeFocusAndScrollWidget(g_ui.currentScreen, open ? g_ui.hudMotionBackBtn : g_ui.hudMotionBtn, 0.0f);
}

float ComputeOsdWidgetScrollNorm(void* targetWidget) {
    if (!targetWidget || g_ui.osdWidgets.size() <= 10) return 0.0f;
    for (size_t i = 0; i < g_ui.osdWidgets.size(); ++i) {
        if (g_ui.osdWidgets[i] == targetWidget) {
            if (i <= 4) return 0.0f;
            float denom = static_cast<float>(g_ui.osdWidgets.size() - 10);
            return std::clamp(static_cast<float>(i - 4) / (denom > 1.0f ? denom : 1.0f), 0.0f, 1.0f);
        }
    }
    return 0.0f;
}

void SetHudElemSubmenuOpen(int slot) {
    const bool open = (slot >= 0 && slot < HUD_ELEM_COUNT);
    if (open && g_ui.activeHudElemSubmenu == slot) return;
    if (!open && g_ui.activeHudElemSubmenu < 0) return;

    CloseOptionsComboDropdown(g_ui.currentScreen);
    if (open && g_ui.inHudMotionSubmenu) {
        g_ui.inHudMotionSubmenu = false;
        for (void* row : g_ui.hudMotionSubmenuRows) {
            SetRowVisibleAndEnabled(row, false);
        }
    }

    const int prevSlot = g_ui.activeHudElemSubmenu;
    g_ui.activeHudElemSubmenu = open ? slot : -1;

    if (open) {
        g_ui.selectedHudElement = slot;
        g_ui.hoveredHudElem = slot;
        LogInfo("[Menu] HUD Element sub-menu -> OPEN (%s)", menu_text::kHudElementLabels[slot]);
    } else {
        LogInfo("[Menu] HUD Element sub-menu -> CLOSED (returning to OSD tab)");
    }

    for (void* row : g_ui.osdRows) {
        SetRowVisibleAndEnabled(row, !open);
    }
    RefreshHudCurveStrengthRowVisibility();
    for (int i = 0; i < HUD_ELEM_COUNT; ++i) {
        if (g_ui.hudElemVanillaToggleRow[i]) {
            SetRowVisibleAndEnabled(g_ui.hudElemVanillaToggleRow[i], open && (i == slot));
        }
    }
    for (void* row : g_ui.hudElemSharedRows) {
        SetRowVisibleAndEnabled(row, open);
    }
    if (!open) {
        HideConditionalHudElemRows();
    }
    g_ui.activeCustomHoverCtrl = nullptr;

    if (open) {
        SyncHudLayoutControlsFromSettings(true, -1, HUD_EDIT_AXIS_BOTH);
    } else if (ShouldShowHudLayoutPreview(g_ui.currentScreen)) {
        g_ui.hoveredHudElem = (prevSlot >= 0 && prevSlot < HUD_ELEM_COUNT) ? prevSlot : -1;
        RefreshHudLayoutPreview(g_ui.currentScreen, GetCurrentPreviewSlot());
    }

    RefreshApplyButtonVisibility(g_ui.currentScreen);

    if (open) {
        SafeFocusAndScrollWidget(g_ui.currentScreen, g_ui.hudLayoutBackBtn, 0.0f);
    } else {
        void* focusBtn = (prevSlot >= 0 && prevSlot < HUD_ELEM_COUNT && g_ui.hudElemSubmenuBtns[prevSlot])
                             ? g_ui.hudElemSubmenuBtns[prevSlot]
                             : (!g_ui.osdWidgets.empty() ? g_ui.osdWidgets.front() : nullptr);
        SafeFocusAndScrollWidget(g_ui.currentScreen, focusBtn, ComputeOsdWidgetScrollNorm(focusBtn));
    }
}

void Hook_OpenSubmenuClick(void* /*capture*/) {
    SetFovSubmenuOpen(true);
}

void Hook_CloseSubmenuClick(void* /*capture*/) {
    SetFovSubmenuOpen(false);
}

void Hook_OpenHudMotionClick(void* /*capture*/) {
    SetHudMotionSubmenuOpen(true);
}

void Hook_CloseHudMotionClick(void* /*capture*/) {
    SetHudMotionSubmenuOpen(false);
}

void Hook_OpenHudElemClick(void* capture) {
    if (!capture) return;
    int slot = static_cast<int>(reinterpret_cast<const uint64_t*>(capture)[1]);
    SetHudElemSubmenuOpen(slot);
}

void Hook_CloseHudElemClick(void* /*capture*/) {
    SetHudElemSubmenuOpen(-1);
}

void Hook_ResetHudLayoutElemClick(void* /*capture*/) {
    auto& hl = GetSettings().hudLayout;
    const int slot = std::clamp(g_ui.selectedHudElement, 0, HUD_ELEM_COUNT - 1);
    hl.ResetElementToDefault(slot);
    NotifyHudLayoutChanged(slot, HUD_EDIT_AXIS_BOTH);
    SyncHudLayoutControlsFromSettings(true, slot, HUD_EDIT_AXIS_BOTH);
    RefreshApplyButtonVisibility(g_ui.currentScreen);
    LogInfo("[Menu] Reset HUD Layout element '%s' to vanilla defaults.", kHudElementSlots[slot].iniKey);
}

void Hook_OnHudMotionSliderChanged(void* capture, const float* newValPtr) {
    if (g_ui.suppressSliderCb || !capture || !newValPtr) return;
    int slot = static_cast<int>(*reinterpret_cast<const uint64_t*>(capture));
    if (slot < 0 || slot >= HUD_MOTION_COUNT) return;

    float val = std::round((*newValPtr) * 100.0f);
    if (val < kHudMotionMin) val = kHudMotionMin;
    if (val > kHudMotionMax) val = kHudMotionMax;

    if (std::fabs(GetSettings().hudMotion[slot] - val) < 0.25f) {
        return;
    }

    LogInfo("[Menu] HUD Motion slider changed: %s -> %.0f", kHudMotionSlots[slot].iniKey, val);
    NotifyHudMotionChanged(slot, val);
    UpdateHudMotionChangedDot(slot, val);
    RefreshApplyButtonVisibility(g_ui.currentScreen);
}

// Tab 2 (OSD) row spy: stores origVtable in capture[7] so capture[0..1] used by
// AddSmartScreenBoolToggle and WrapSmartScreenComboTabs stay completely untouched.
void* Hook_OsdRowSpyInvoke(void* capture, void** pPanel, const char** pElemPath, void** pRowElem) {
    auto* cap = reinterpret_cast<uint64_t*>(capture);
    auto* origVtable = reinterpret_cast<CmuiFuncVtable*>(cap[7]);
    if (pRowElem && *pRowElem) {
        g_ui.osdRows.push_back(*pRowElem);
    }
    void* widget = nullptr;
    if (origVtable && origVtable->invoke) {
        auto origInvoke = reinterpret_cast<FnWidgetFactoryInvoke>(origVtable->invoke);
        widget = origInvoke(capture, pPanel, pElemPath, pRowElem);
    }
    if (widget) {
        g_ui.osdWidgets.push_back(widget);
        // Rename vanilla "Full" (OSD master combo at [screen + 0x978]) to "Visibility"
        if (g_ui.currentScreen && g_exeBase != 0) {
            void* fullOsdWidget = nullptr;
            if (SafeReadPtr(reinterpret_cast<uintptr_t>(g_ui.currentScreen) + kOffScreenFullOsdCombo, &fullOsdWidget) &&
                fullOsdWidget == widget) {
                SetWidgetLabelText(widget, kOffComboLabelObj, menu_text::kOsdVisibilityLabel);
            }
        }
    }
    ++g_ui.invokedOsdCount;
    if (g_ui.expectedOsdCount > 0 && g_ui.invokedOsdCount >= g_ui.expectedOsdCount && !g_ui.osdWidgets.empty()) {
        BindCustomNavWrap(g_ui.osdWidgets.back(), NavWrapMode::OsdBottomDown);
    }
    return widget;
}

void Hook_OsdRowSpyCopy(void* dst, const void* src) {
    auto* srcCap = reinterpret_cast<const uint64_t*>(src);
    auto* dstCap = reinterpret_cast<uint64_t*>(dst);
    auto* origVtable = reinterpret_cast<CmuiFuncVtable*>(srcCap[7]);
    if (origVtable && origVtable->copy) {
        reinterpret_cast<FnCaptureCopyMove>(origVtable->copy)(dst, src);
    }
    dstCap[7] = srcCap[7];
}

void Hook_OsdRowSpyMove(void* dst, const void* src) {
    auto* srcCap = reinterpret_cast<const uint64_t*>(src);
    auto* dstCap = reinterpret_cast<uint64_t*>(dst);
    auto* origVtable = reinterpret_cast<CmuiFuncVtable*>(srcCap[7]);
    uint64_t savedVt = srcCap[7];
    if (origVtable && origVtable->move) {
        reinterpret_cast<FnCaptureCopyMove>(origVtable->move)(dst, src);
    }
    dstCap[7] = savedVt;
}

void Hook_OsdRowSpyDestroy(void* capture) {
    auto* cap = reinterpret_cast<uint64_t*>(capture);
    auto* origVtable = reinterpret_cast<CmuiFuncVtable*>(cap[7]);
    if (origVtable && origVtable->destroy) {
        reinterpret_cast<FnVoidCapture>(origVtable->destroy)(capture);
    }
}

// Moved vanilla OSD toggle spy: stores HudElementSlot in capture[6] and origVtable in capture[7]
// (AddSmartScreenBoolToggle only uses capture[0..1]). Starts hidden until its element submenu opens.
void* Hook_OsdMovedToggleSpyInvoke(void* capture, void** pPanel, const char** pElemPath, void** pRowElem) {
    auto* cap = reinterpret_cast<uint64_t*>(capture);
    const int slot = static_cast<int>(cap[6]);
    auto* origVtable = reinterpret_cast<CmuiFuncVtable*>(cap[7]);
    void* widget = nullptr;
    if (origVtable && origVtable->invoke) {
        auto origInvoke = reinterpret_cast<FnWidgetFactoryInvoke>(origVtable->invoke);
        widget = origInvoke(capture, pPanel, pElemPath, pRowElem);
    }
    if (slot >= 0 && slot < HUD_ELEM_COUNT) {
        if (widget && slot == HUD_ELEM_SPEEDOMETER) {
            SetWidgetLabelText(widget, kOffComboLabelObj, "Speedometer");
        }
        if (pRowElem && *pRowElem) {
            g_ui.hudElemVanillaToggleRow[slot] = *pRowElem;
            SetRowVisibleAndEnabled(*pRowElem, false);
        }
    }
    return widget;
}

void Hook_OsdMovedToggleSpyCopy(void* dst, const void* src) {
    auto* srcCap = reinterpret_cast<const uint64_t*>(src);
    auto* dstCap = reinterpret_cast<uint64_t*>(dst);
    auto* origVtable = reinterpret_cast<CmuiFuncVtable*>(srcCap[7]);
    if (origVtable && origVtable->copy) {
        reinterpret_cast<FnCaptureCopyMove>(origVtable->copy)(dst, src);
    }
    dstCap[6] = srcCap[6];
    dstCap[7] = srcCap[7];
}

void Hook_OsdMovedToggleSpyMove(void* dst, const void* src) {
    auto* srcCap = reinterpret_cast<const uint64_t*>(src);
    auto* dstCap = reinterpret_cast<uint64_t*>(dst);
    auto* origVtable = reinterpret_cast<CmuiFuncVtable*>(srcCap[7]);
    uint64_t savedSlot = srcCap[6];
    uint64_t savedVt   = srcCap[7];
    if (origVtable && origVtable->move) {
        reinterpret_cast<FnCaptureCopyMove>(origVtable->move)(dst, src);
    }
    dstCap[6] = savedSlot;
    dstCap[7] = savedVt;
}

void Hook_OnCameraSliderChanged(void* capture, const float* newValPtr) {
    if (g_ui.suppressSliderCb || !capture || !newValPtr) return;
    int slot = static_cast<int>(*reinterpret_cast<const uint64_t*>(capture));
    if (slot < 0 || slot >= CAM_COUNT) return;

    float deg = std::round((*newValPtr) * 100.0f);
    if (deg < kFovMinDeg) deg = kFovMinDeg;
    if (deg > kFovMaxDeg) deg = kFovMaxDeg;

    if (std::fabs(GetSettings().cameraFovDeg[slot] - deg) < 0.25f) {
        return;
    }

    LogInfo("[Menu] Camera FOV slider changed: %s -> %.0f deg", kCameraSlots[slot].iniKey, deg);
    NotifyCameraFovChanged(slot, deg);
    UpdateSliderChangedDot(slot, deg);
    RefreshApplyButtonVisibility(g_ui.currentScreen);
}

void* Hook_GameplayRowSpyInvoke(void* capture, void** pPanel, const char** pElemPath, void** pRowElem) {
    auto* cap = reinterpret_cast<uint64_t*>(capture);
    auto* origVtable = reinterpret_cast<CmuiFuncVtable*>(cap[1]);
    if (pRowElem && *pRowElem) {
        g_ui.gameplayRows.push_back(*pRowElem);
    }
    void* widget = nullptr;
    if (origVtable && origVtable->invoke) {
        auto origInvoke = reinterpret_cast<FnWidgetFactoryInvoke>(origVtable->invoke);
        widget = origInvoke(capture, pPanel, pElemPath, pRowElem);
    }
    if (widget && pRowElem && *pRowElem) {
        OnOptionsComboWidgetCreated(g_ui.currentScreen, widget, *pRowElem);
    }
    if (widget) {
        g_ui.gameplayWidgets.push_back(widget);
    }
    ++g_ui.invokedGameplayCount;
    if (g_ui.expectedGameplayCount > 0 && g_ui.invokedGameplayCount >= g_ui.expectedGameplayCount && !g_ui.gameplayWidgets.empty()) {
        BindCustomNavWrap(g_ui.gameplayWidgets.back(), NavWrapMode::GameplayBottomDown);
    }
    return widget;
}

void* CreateNativeButtonRowCustomInfo(void* screen, void* panel, const char* elemPath,
                                      const char* label, CmuiFuncVtable* clickVtable,
                                      const char* infoText,
                                      uint64_t clickArg1 = 0,
                                      int previewTag = kPreviewHoverLeave) {
    auto fnCreateBtn = reinterpret_cast<FnCreateButtonWidget>(g_exeBase + kRvaCreateButtonWidget);

    CmuiFunc onClick{};
    onClick.vtable = clickVtable;
    onClick.capture[0] = reinterpret_cast<uint64_t>(screen);
    onClick.capture[1] = clickArg1;

    void* btn = fnCreateBtn(screen, panel, elemPath, label, &onClick, 0);
    if (btn && infoText) {
        BindCustomHoverInfo(screen, btn, infoText, nullptr, previewTag);
    }
    return btn;
}

void* Hook_FovSubmenuBtnFactoryInvoke(void* capture, void** pPanel, const char** pElemPath, void** pRowElem) {
    void* screen = reinterpret_cast<void*>(reinterpret_cast<uint64_t*>(capture)[0]);
    void* panel = pPanel ? *pPanel : nullptr;
    const char* elemPath = pElemPath ? *pElemPath : "";
    if (pRowElem && *pRowElem) {
        g_ui.gameplayRows.push_back(*pRowElem);
    }
    LogInfo("[Menu] Creating native 'Field of View' button row (path=%s)", elemPath);
    void* btn = CreateNativeButtonRowCustomInfo(
        screen, panel, elemPath, menu_text::kFieldOfViewLabel, &g_openSubmenuClickVtable,
        menu_text::kFieldOfViewInfo);
    if (btn) {
        g_ui.fovSubmenuBtn = btn;
        g_ui.gameplayWidgets.push_back(btn);
    }
    ++g_ui.invokedGameplayCount;
    if (g_ui.expectedGameplayCount > 0 && g_ui.invokedGameplayCount >= g_ui.expectedGameplayCount && !g_ui.gameplayWidgets.empty()) {
        BindCustomNavWrap(g_ui.gameplayWidgets.back(), NavWrapMode::GameplayBottomDown);
    }
    return btn;
}

void* Hook_BackBtnFactoryInvoke(void* capture, void** pPanel, const char** pElemPath, void** pRowElem) {
    void* screen = reinterpret_cast<void*>(reinterpret_cast<uint64_t*>(capture)[0]);
    void* panel = pPanel ? *pPanel : nullptr;
    const char* elemPath = pElemPath ? *pElemPath : "";
    void* btn = CreateNativeButtonRowCustomInfo(
        screen, panel, elemPath, menu_text::kBackToGameplayLabel, &g_closeSubmenuClickVtable,
        menu_text::kBackToGameplayInfo);
    if (btn) {
        g_ui.fovBackBtn = btn;
        g_ui.fovSubmenuWidgets.push_back(btn);
        BindCustomNavWrap(btn, NavWrapMode::FovBackUp);
    }
    if (pRowElem && *pRowElem) {
        g_ui.fovSubmenuRows.push_back(*pRowElem);
        SetRowVisibleAndEnabled(*pRowElem, false);
    }
    return btn;
}

void* Hook_CameraSliderFactoryInvoke(void* capture, void** pPanel, const char** pElemPath, void** pRowElem) {
    auto* cap = reinterpret_cast<uint64_t*>(capture);
    void* screen = reinterpret_cast<void*>(cap[0]);
    int slot = static_cast<int>(cap[1]);
    if (slot < 0 || slot >= CAM_COUNT) return nullptr;

    void* panel = pPanel ? *pPanel : nullptr;
    const char* elemPath = pElemPath ? *pElemPath : "";

    auto fnFindElem = reinterpret_cast<FnFindElementByPath>(g_exeBase + kRvaFindElementByPath);
    auto fnGetRoot = reinterpret_cast<FnGetRootElement>(g_exeBase + kRvaGetRootElement);
    auto fnConstructSlider = reinterpret_cast<FnConstructSlider>(g_exeBase + kRvaConstructSlider);
    auto fnAttachWidget = reinterpret_cast<FnAttachWidget>(g_exeBase + kRvaAttachWidget);
    auto fnSetSliderCb = reinterpret_cast<FnSetSliderCallback>(g_exeBase + kRvaSetSliderCallback);
    auto fnSetSliderVal = reinterpret_cast<FnSetSliderValue>(g_exeBase + kRvaSetSliderValue);
    auto fnGetLng = reinterpret_cast<FnGetLocalizedString>(g_exeBase + kRvaGetLocalizedString);
    auto fnGetAlloc = reinterpret_cast<FnGetUiAllocator>(g_exeBase + kRvaGetUiAllocator);

    // 1. Resolve target container element inside panel (64-byte buffer for safe smart-ptr return)
    uint64_t elemBuf[8] = {};
    void** elemSlot = (elemPath && elemPath[0])
                          ? fnFindElem(panel, reinterpret_cast<void**>(elemBuf), elemPath)
                          : fnGetRoot(panel, reinterpret_cast<void**>(elemBuf));
    void* resolvedElem = elemSlot ? *elemSlot : nullptr;
    if (!resolvedElem) {
        LogWarn("[Menu] Failed to resolve slider element for slot %d (%s)", slot, elemPath);
        return nullptr;
    }

    // 2. Construct native slider (30..120, step 5 -> 0.30..1.20, step 0.05 with game's x100 formatter)
    SliderDesc desc{};
    desc.minVal = kFovMinDeg / 100.0f;
    desc.maxVal = kFovMaxDeg / 100.0f;
    desc.step = kFovStepDeg / 100.0f;
    desc.pad = 0;
    desc.formatter.vtable = &g_fovFormatterVtable;

    void* uniqueSlider = nullptr;
    void** retPtr = fnConstructSlider(&uniqueSlider, &resolvedElem, &desc);
    void* rawSlider = retPtr ? *retPtr : nullptr;
    if (retPtr) *retPtr = nullptr;

    // Clean up residual uniqueSlider if different
    if (uniqueSlider != nullptr) {
        void* alloc = fnGetAlloc();
        if (alloc) {
            auto** objVt = *reinterpret_cast<void***>(uniqueSlider);
            using FnDtor = void(*)(void*, int);
            reinterpret_cast<FnDtor>(objVt[1])(uniqueSlider, 0);
            auto** allocVt = *reinterpret_cast<void***>(alloc);
            using FnFree = void(*)(void*, void*);
            reinterpret_cast<FnFree>(allocVt[2])(alloc, uniqueSlider);
        }
    }

    if (!rawSlider) {
        LogWarn("[Menu] ConstructSlider returned null for slot %d", slot);
        return nullptr;
    }

    // 3. Attach slider to panel
    void* slider = fnAttachWidget(panel, &rawSlider);
    if (!slider) {
        LogWarn("[Menu] AttachWidget returned null for slot %d", slot);
        return nullptr;
    }
    g_ui.cameraSliders[slot] = slider;

    // 4. Bind OnValueChanged callback carrying camera slot index in capture[0]
    CmuiFunc onChanged{};
    onChanged.vtable = &g_camSliderChangedVtable;
    onChanged.capture[0] = static_cast<uint64_t>(slot);
    fnSetSliderCb(slider, &onChanged);

    // 5. Set localized camera label (falling back to English if lookup fails)
    const char* label = fnGetLng(screen, kCameraSlots[slot].lngKey);
    if (!label || label[0] == '\0') {
        label = menu_text::kCameraFallbackLabels[slot];
    }
    SetWidgetLabelText(slider, kOffSliderLabelObj, label);

    // 6. Bind camera-specific hover info panel text + hover audio across slider and children
    BindCustomHoverInfo(screen, slider, menu_text::kCameraInfoTexts[slot]);
    BindSliderChildrenCustomHoverInfo(screen, slider, menu_text::kCameraInfoTexts[slot]);

    // 7. Set initial slider value without triggering a write-back, and sync changed_option dot
    const auto& cfg = GetSettings();
    float initDeg = (cfg.cameraFovDeg[slot] > 0.0f) ? cfg.cameraFovDeg[slot] : kCameraSlots[slot].sliderDefaultDeg;
    g_ui.suppressSliderCb = true;
    fnSetSliderVal(slider, initDeg / 100.0f);
    g_ui.suppressSliderCb = false;
    UpdateSliderChangedDot(slot, initDeg);

    // 8. Start hidden until user opens "Field of View"
    g_ui.fovSubmenuWidgets.push_back(slider);
    if (pRowElem && *pRowElem) {
        g_ui.fovSubmenuRows.push_back(*pRowElem);
        SetRowVisibleAndEnabled(*pRowElem, false);
    }

    LogInfo("[Menu] Created native FOV slider [%d] \"%s\" (init=%.0f deg)", slot, label, initDeg);
    return slider;
}

void* Hook_HudMotionBtnFactoryInvoke(void* capture, void** pPanel, const char** pElemPath, void** pRowElem) {
    void* screen = reinterpret_cast<void*>(reinterpret_cast<uint64_t*>(capture)[0]);
    void* panel = pPanel ? *pPanel : nullptr;
    const char* elemPath = pElemPath ? *pElemPath : "";
    if (pRowElem && *pRowElem) {
        g_ui.osdRows.push_back(*pRowElem);
    }
    LogInfo("[Menu] Creating native 'HUD Motion' button row in OSD tab (path=%s)", elemPath);
    void* btn = CreateNativeButtonRowCustomInfo(
        screen, panel, elemPath, menu_text::kHudMotionLabel, &g_openHudMotionClickVtable,
        menu_text::kHudMotionInfo, 0, kPreviewHoverOverview);
    if (btn) {
        g_ui.hudMotionBtn = btn;
        g_ui.osdWidgets.push_back(btn);
    }
    return btn;
}

void* Hook_HudMotionBackBtnFactoryInvoke(void* capture, void** pPanel, const char** pElemPath, void** pRowElem) {
    void* screen = reinterpret_cast<void*>(reinterpret_cast<uint64_t*>(capture)[0]);
    void* panel = pPanel ? *pPanel : nullptr;
    const char* elemPath = pElemPath ? *pElemPath : "";
    void* btn = CreateNativeButtonRowCustomInfo(
        screen, panel, elemPath, menu_text::kBackToOsdLabel, &g_closeHudMotionClickVtable,
        menu_text::kBackToOsdInfo);
    if (btn) {
        g_ui.hudMotionBackBtn = btn;
        g_ui.hudMotionSubmenuWidgets.push_back(btn);
        BindCustomNavWrap(btn, NavWrapMode::HudMotionBackUp);
    }
    if (pRowElem && *pRowElem) {
        g_ui.hudMotionSubmenuRows.push_back(*pRowElem);
        SetRowVisibleAndEnabled(*pRowElem, false);
    }
    return btn;
}

void* Hook_HudMotionSliderFactoryInvoke(void* capture, void** pPanel, const char** pElemPath, void** pRowElem) {
    auto* cap = reinterpret_cast<uint64_t*>(capture);
    void* screen = reinterpret_cast<void*>(cap[0]);
    int slot = static_cast<int>(cap[1]);
    if (slot < 0 || slot >= HUD_MOTION_COUNT) return nullptr;

    void* panel = pPanel ? *pPanel : nullptr;
    const char* elemPath = pElemPath ? *pElemPath : "";

    auto fnFindElem = reinterpret_cast<FnFindElementByPath>(g_exeBase + kRvaFindElementByPath);
    auto fnGetRoot = reinterpret_cast<FnGetRootElement>(g_exeBase + kRvaGetRootElement);
    auto fnConstructSlider = reinterpret_cast<FnConstructSlider>(g_exeBase + kRvaConstructSlider);
    auto fnAttachWidget = reinterpret_cast<FnAttachWidget>(g_exeBase + kRvaAttachWidget);
    auto fnSetSliderCb = reinterpret_cast<FnSetSliderCallback>(g_exeBase + kRvaSetSliderCallback);
    auto fnSetSliderVal = reinterpret_cast<FnSetSliderValue>(g_exeBase + kRvaSetSliderValue);
    auto fnGetAlloc = reinterpret_cast<FnGetUiAllocator>(g_exeBase + kRvaGetUiAllocator);

    uint64_t elemBuf[8] = {};
    void** elemSlot = (elemPath && elemPath[0])
                          ? fnFindElem(panel, reinterpret_cast<void**>(elemBuf), elemPath)
                          : fnGetRoot(panel, reinterpret_cast<void**>(elemBuf));
    void* resolvedElem = elemSlot ? *elemSlot : nullptr;
    if (!resolvedElem) {
        LogWarn("[Menu] Failed to resolve HUD Motion slider element for slot %d (%s)", slot, elemPath);
        return nullptr;
    }

    // Native 0..100 slider (step 5) using engine's x100 formatter (0.00..1.00 -> "0".."100")
    SliderDesc desc{};
    desc.minVal = kHudMotionMin / 100.0f;
    desc.maxVal = kHudMotionMax / 100.0f;
    desc.step = kHudMotionStep / 100.0f;
    desc.pad = 0;
    desc.formatter.vtable = &g_fovFormatterVtable;

    void* uniqueSlider = nullptr;
    void** retPtr = fnConstructSlider(&uniqueSlider, &resolvedElem, &desc);
    void* rawSlider = retPtr ? *retPtr : nullptr;
    if (retPtr) *retPtr = nullptr;

    if (uniqueSlider != nullptr) {
        void* alloc = fnGetAlloc();
        if (alloc) {
            auto** objVt = *reinterpret_cast<void***>(uniqueSlider);
            using FnDtor = void(*)(void*, int);
            reinterpret_cast<FnDtor>(objVt[1])(uniqueSlider, 0);
            auto** allocVt = *reinterpret_cast<void***>(alloc);
            using FnFree = void(*)(void*, void*);
            reinterpret_cast<FnFree>(allocVt[2])(alloc, uniqueSlider);
        }
    }

    if (!rawSlider) {
        LogWarn("[Menu] ConstructSlider returned null for HUD Motion slot %d", slot);
        return nullptr;
    }

    void* slider = fnAttachWidget(panel, &rawSlider);
    if (!slider) {
        LogWarn("[Menu] AttachWidget returned null for HUD Motion slot %d", slot);
        return nullptr;
    }
    g_ui.hudMotionSliders[slot] = slider;

    CmuiFunc onChanged{};
    onChanged.vtable = &g_hudMotionSliderChangedVtable;
    onChanged.capture[0] = static_cast<uint64_t>(slot);
    fnSetSliderCb(slider, &onChanged);

    SetWidgetLabelText(slider, kOffSliderLabelObj, menu_text::kHudMotionSlotLabels[slot]);

    BindCustomHoverInfo(screen, slider, menu_text::kHudMotionSlotInfoTexts[slot]);
    BindSliderChildrenCustomHoverInfo(screen, slider, menu_text::kHudMotionSlotInfoTexts[slot]);

    float initVal = GetSettings().hudMotion[slot];
    g_ui.suppressSliderCb = true;
    fnSetSliderVal(slider, initVal / 100.0f);
    g_ui.suppressSliderCb = false;
    UpdateHudMotionChangedDot(slot, initVal);

    g_ui.hudMotionSubmenuWidgets.push_back(slider);
    if (pRowElem && *pRowElem) {
        g_ui.hudMotionSubmenuRows.push_back(*pRowElem);
        SetRowVisibleAndEnabled(*pRowElem, false);
    }

    LogInfo("[Menu] Created native HUD Motion slider [%d] \"%s\" (init=%.0f)",
            slot, menu_text::kHudMotionSlotLabels[slot], initVal);
    return slider;
}

void Hook_OnHudMotionRollChanged(void* /*capture*/, const uint8_t* newValPtr) {
    if (g_ui.suppressToggleCb || !newValPtr) return;
    bool newVal = (*newValPtr != 0);
    if (GetSettings().hudMotionRoll == newVal) return;

    LogInfo("[Menu] HUD Motion Rotation toggle changed -> %s", newVal ? "ON" : "OFF");
    NotifyHudMotionRotationChanged(newVal);
    UpdateHudMotionRollDot(newVal);
    RefreshApplyButtonVisibility(g_ui.currentScreen);
}

void* Hook_HudMotionRollPostCreate(void* /*capture*/, void** /*pPanel*/, const char** /*pElemPath*/, void** /*pRowElem*/) {
    void* toggle = g_ui.hudMotionRollToggle;
    if (!toggle) return nullptr;

    bool initVal = GetSettings().hudMotionRoll;
    auto fnSetToggle = reinterpret_cast<FnSetToggleValue>(g_exeBase + kRvaSetToggleValue);
    g_ui.suppressToggleCb = true;
    fnSetToggle(toggle, initVal ? 1 : 0);
    g_ui.suppressToggleCb = false;
    UpdateHudMotionRollDot(initVal);

    LogInfo("[Menu] Initialized 'Rotation' toggle in HUD Motion submenu (init=%s)", initVal ? "ON" : "OFF");
    return nullptr;
}

void* Hook_HudMotionRollSpyInvoke(void* capture, void** pPanel, const char** pElemPath, void** pRowElem) {
    auto* cap = reinterpret_cast<uint64_t*>(capture);
    auto* origVtable = reinterpret_cast<CmuiFuncVtable*>(cap[7]);
    void* widget = nullptr;
    if (origVtable && origVtable->invoke) {
        auto origInvoke = reinterpret_cast<FnWidgetFactoryInvoke>(origVtable->invoke);
        widget = origInvoke(capture, pPanel, pElemPath, pRowElem);
    }
    if (widget) {
        g_ui.hudMotionRollToggle = widget;
        g_ui.hudMotionSubmenuWidgets.push_back(widget);
        BindCustomHoverInfo(g_ui.currentScreen, widget, menu_text::kHudMotionRollInfo);
        BindCustomNavWrap(widget, NavWrapMode::HudMotionTailDown);
    }
    if (pRowElem && *pRowElem) {
        g_ui.hudMotionSubmenuRows.push_back(*pRowElem);
        SetRowVisibleAndEnabled(*pRowElem, false);
    }
    return widget;
}

// ---- HUD Layout submenu factories & callbacks ----

void* CreateNativeComboU8Row(void* screen, void* panel, const char* elemPath, void* rowElem,
                             const char* rowLabel,
                             const char* const* optionLabels, size_t optionCount,
                             uint8_t initialValue,
                             HudLayoutComboKind kind,
                             const char* infoText,
                             int previewTag = kPreviewHoverLeave) {
    if (!panel || !optionLabels || optionCount == 0 || g_exeBase == 0) return nullptr;

    auto fnSetStr      = reinterpret_cast<FnSetEngineString>(g_exeBase + kRvaSetEngineString);
    auto fnCreateCombo = reinterpret_cast<FnCreateComboValueU8>(g_exeBase + kRvaCreateComboValueU8);
    auto fnGetAlloc    = reinterpret_cast<FnGetUiAllocator>(g_exeBase + kRvaGetUiAllocator);
    auto fnSetToggle   = reinterpret_cast<FnSetToggleValue>(g_exeBase + kRvaSetToggleValue);

    std::vector<ComboOptionU8> opts(optionCount);
    for (size_t i = 0; i < optionCount; ++i) {
        opts[i].value = static_cast<uint8_t>(i);
        std::memset(opts[i].pad, 0, sizeof(opts[i].pad));
        std::memset(&opts[i].label, 0, sizeof(EngineUiString));
        opts[i].label.cap = 15;
        fnSetStr(&opts[i].label, optionLabels[i] ? optionLabels[i] : "");
    }

    ComboOptionU8Vec vec{opts.data(), opts.data() + opts.size(), opts.data() + opts.size()};
    void* widget = fnCreateCombo(panel, elemPath ? elemPath : "", &vec);

    // Free any non-SSO temporary strings via UI allocator
    void* alloc = fnGetAlloc();
    for (size_t i = 0; i < optionCount; ++i) {
        if (opts[i].label.cap >= 16 && alloc) {
            void* ptr = *reinterpret_cast<void**>(opts[i].label.buf);
            if (ptr) {
                auto** allocVt = *reinterpret_cast<void***>(alloc);
                using FnFree = void(*)(void*, void*);
                reinterpret_cast<FnFree>(allocVt[2])(alloc, ptr);
            }
        }
    }

    if (!widget) {
        LogWarn("[Menu] CreateComboValueU8 returned null for '%s'", rowLabel ? rowLabel : "?");
        return nullptr;
    }

    // Bind onValueChanged CmuiFunc directly into [widget + 0x1E8]
    auto* cbSlot = reinterpret_cast<CmuiFunc*>(reinterpret_cast<uintptr_t>(widget) + kOffComboOnChanged);
    if (cbSlot->vtable && cbSlot->vtable->destroy) {
        reinterpret_cast<FnVoidCapture>(cbSlot->vtable->destroy)(cbSlot->capture);
    }
    std::memset(cbSlot->capture, 0, sizeof(cbSlot->capture));
    cbSlot->vtable = &g_hudLayoutComboChangedVtable;
    cbSlot->capture[0] = static_cast<uint64_t>(kind);

    // Set row title text
    SetWidgetLabelText(widget, kOffComboLabelObj, rowLabel);

    // Set initial option cleanly without triggering callback
    g_ui.suppressLayoutCb = true;
    fnSetToggle(widget, initialValue);
    g_ui.suppressLayoutCb = false;
    reinterpret_cast<FnUiSetBool>(g_exeBase + kRvaSetChangedOptionVis)(widget, 0);

    // Upgrade via OptionsComboUi: 2 options -> native Toggle Switch, 3+ options -> native Floating Dropdown
    if (rowElem) {
        OnOptionsComboWidgetCreated(screen, widget, rowElem);
    }

    if (infoText) {
        BindCustomHoverInfo(screen, widget, infoText, nullptr, previewTag);
    }
    return widget;
}

void* Hook_PauseWhileUnfocusedFactoryInvoke(void* capture, void** pPanel, const char** pElemPath, void** pRowElem) {
    void* screen = capture ? reinterpret_cast<void*>(reinterpret_cast<uint64_t*>(capture)[0]) : g_ui.currentScreen;
    void* panel = pPanel ? *pPanel : nullptr;
    const char* elemPath = pElemPath ? *pElemPath : "";
    void* rowElem = pRowElem ? *pRowElem : nullptr;
    if (rowElem) {
        g_ui.gameplayRows.push_back(rowElem);
    }

    const bool initVal = GetSettings().pauseWhileUnfocused;
    void* widget = CreateNativeComboU8Row(
        screen,
        panel,
        elemPath,
        rowElem,
        menu_text::kPauseWhileUnfocusedLabel,
        menu_text::kOffOnLabels.data(),
        menu_text::kOffOnLabels.size(),
        initVal ? 1u : 0u,
        HUD_LAYOUT_COMBO_PAUSE_WHILE_UNFOCUSED,
        menu_text::kPauseWhileUnfocusedInfo);
    if (widget) {
        g_ui.pauseWhileUnfocusedToggle = widget;
        UpdatePauseWhileUnfocusedDot(initVal);
        g_ui.gameplayWidgets.push_back(widget);
    }
    ++g_ui.invokedGameplayCount;
    if (g_ui.expectedGameplayCount > 0 && g_ui.invokedGameplayCount >= g_ui.expectedGameplayCount && !g_ui.gameplayWidgets.empty()) {
        BindCustomNavWrap(g_ui.gameplayWidgets.back(), NavWrapMode::GameplayBottomDown);
    }
    LogInfo("[Menu] Created 'Pause While Unfocused' toggle in Options -> Gameplay (init=%s)",
            initVal ? "ON" : "OFF");
    return widget;
}

void* Hook_AutosaveSettingsFactoryInvoke(void* capture, void** pPanel, const char** pElemPath, void** pRowElem) {
    void* screen = capture ? reinterpret_cast<void*>(reinterpret_cast<uint64_t*>(capture)[0]) : g_ui.currentScreen;
    void* panel = pPanel ? *pPanel : nullptr;
    const char* elemPath = pElemPath ? *pElemPath : "";
    void* rowElem = pRowElem ? *pRowElem : nullptr;
    if (rowElem) {
        g_ui.gameplayRows.push_back(rowElem);
    }

    const bool initVal = GetSettings().autosaveSettings;
    void* widget = CreateNativeComboU8Row(
        screen,
        panel,
        elemPath,
        rowElem,
        menu_text::kAutosaveSettingsLabel,
        menu_text::kOffOnLabels.data(),
        menu_text::kOffOnLabels.size(),
        initVal ? 1u : 0u,
        HUD_LAYOUT_COMBO_AUTOSAVE_SETTINGS,
        menu_text::kAutosaveSettingsInfo);
    if (widget) {
        g_ui.autosaveSettingsToggle = widget;
        UpdateAutosaveSettingsDot(initVal);
        g_ui.gameplayWidgets.push_back(widget);
    }
    ++g_ui.invokedGameplayCount;
    if (g_ui.expectedGameplayCount > 0 && g_ui.invokedGameplayCount >= g_ui.expectedGameplayCount && !g_ui.gameplayWidgets.empty()) {
        BindCustomNavWrap(g_ui.gameplayWidgets.back(), NavWrapMode::GameplayBottomDown);
    }
    LogInfo("[Menu] Created 'Autosave Settings' toggle in Options -> Gameplay (init=%s)",
            initVal ? "ON" : "OFF");
    return widget;
}

void* Hook_CollisionFixFactoryInvoke(void* capture, void** pPanel, const char** pElemPath, void** pRowElem) {
    void* screen = capture ? reinterpret_cast<void*>(reinterpret_cast<uint64_t*>(capture)[0]) : g_ui.currentScreen;
    void* panel = pPanel ? *pPanel : nullptr;
    const char* elemPath = pElemPath ? *pElemPath : "";
    void* rowElem = pRowElem ? *pRowElem : nullptr;
    if (rowElem) {
        g_ui.gameplayRows.push_back(rowElem);
    }

    const CollisionFixPreset initVal = GetSettings().collisionFix.preset;
    void* widget = CreateNativeComboU8Row(
        screen,
        panel,
        elemPath,
        rowElem,
        menu_text::kCollisionFixLabel,
        menu_text::kCollisionFixPresetLabels.data(),
        menu_text::kCollisionFixPresetLabels.size(),
        static_cast<uint8_t>(initVal),
        HUD_LAYOUT_COMBO_COLLISION_FIX,
        menu_text::kCollisionFixInfo);
    if (widget) {
        g_ui.collisionFixCombo = widget;
        UpdateCollisionFixDot(initVal);
        g_ui.gameplayWidgets.push_back(widget);
    }
    ++g_ui.invokedGameplayCount;
    if (g_ui.expectedGameplayCount > 0 && g_ui.invokedGameplayCount >= g_ui.expectedGameplayCount && !g_ui.gameplayWidgets.empty()) {
        BindCustomNavWrap(g_ui.gameplayWidgets.back(), NavWrapMode::GameplayBottomDown);
    }
    LogInfo("[Menu] Created 'AI Vehicle Collision Fix' combo in Options -> Gameplay (init=%s)",
            menu_text::kCollisionFixPresetLabels[static_cast<size_t>(initVal) % COLLISION_FIX_PRESET_COUNT]);
    return widget;
}

void Hook_OnHudLayoutComboChanged(void* capture, const uint8_t* newValPtr) {
    if (g_ui.suppressLayoutCb || !capture || !newValPtr) return;
    auto kind = static_cast<HudLayoutComboKind>(*reinterpret_cast<const uint64_t*>(capture));
    uint8_t val = *newValPtr;

    auto& hl = GetSettings().hudLayout;
    const int slot = std::clamp(g_ui.selectedHudElement, 0, HUD_ELEM_COUNT - 1);

    switch (kind) {
    case HUD_LAYOUT_COMBO_ENABLED: {
        bool en = (val != 0);
        if (hl.enabled == en) return;
        hl.enabled = en;
        NotifyHudLayoutChanged(-1, HUD_EDIT_AXIS_BOTH);
        SyncHudLayoutControlsFromSettings(true, -1, HUD_EDIT_AXIS_BOTH);
        RefreshApplyButtonVisibility(g_ui.currentScreen);
        LogInfo("[Menu] HUD Layout Custom Positions -> %s", en ? "ON" : "OFF");
        break;
    }
    case HUD_LAYOUT_COMBO_PREVENT_OVERLAP: {
        bool po = (val != 0);
        if (hl.preventOverlap == po) return;
        hl.preventOverlap = po;
        NotifyHudLayoutChanged(-1, HUD_EDIT_AXIS_BOTH);
        SyncHudLayoutControlsFromSettings(true, -1, HUD_EDIT_AXIS_BOTH);
        RefreshApplyButtonVisibility(g_ui.currentScreen);
        LogInfo("[Menu] HUD Layout Prevent Overlap -> %s", po ? "ON" : "OFF");
        break;
    }
    case HUD_LAYOUT_COMBO_PREVIEW_MODE: {
        if (val >= HUD_PREVIEW_COUNT) return;
        auto pm = static_cast<HudPreviewMode>(val);
        if (hl.previewMode == pm) return;
        hl.previewMode = pm;
        SyncHudLayoutControlsFromSettings(true, -1, HUD_EDIT_AXIS_BOTH);
        RefreshApplyButtonVisibility(g_ui.currentScreen);
        LogInfo("[Menu] HUD Layout Preview -> %s", menu_text::kHudPreviewModeLabels[val]);
        break;
    }
    case HUD_LAYOUT_COMBO_ANCHOR: {
        if (val >= HUD_ANCHOR_COUNT) return;
        auto newAnchor = static_cast<HudAnchor>(val);
        auto& el = hl.elements[slot];
        if (el.customized && el.anchor == newAnchor) return;

        el.customized = true;
        el.anchor = newAnchor;
        if (!hl.enabled) hl.enabled = true;

        // Preserve (X, Y) across multi-step dropdown selection and clamp into valid bounds for new anchor
        float minX = 0.0f, maxX = 178.0f, minY = 0.0f, maxY = 100.0f;
        GetHudElementSliderBounds(hl, slot, GetHudViewportAspectRatio(), &minX, &maxX, &minY, &maxY);
        el.x = std::clamp(el.x, minX, maxX);
        el.y = std::clamp(el.y, minY, maxY);

        NotifyHudLayoutChanged(slot, HUD_EDIT_AXIS_BOTH);
        SyncHudLayoutControlsFromSettings(true, slot, HUD_EDIT_AXIS_BOTH);
        RefreshApplyButtonVisibility(g_ui.currentScreen);
        LogInfo("[Menu] HUD Layout '%s' anchor -> %s (%.1f, %.1f)",
                kHudElementSlots[slot].iniKey, menu_text::kHudAnchorLabels[val], el.x, el.y);
        break;
    }
    case HUD_LAYOUT_COMBO_ALIGN: {
        if (val >= 4u) return;
        auto newAlign = static_cast<HudContentAlign>(val);
        auto& el = hl.elements[slot];
        if (el.customized && el.align == newAlign) return;

        el.customized = true;
        el.align = newAlign;
        if (!hl.enabled) hl.enabled = true;

        NotifyHudLayoutChanged(slot, HUD_EDIT_AXIS_BOTH);
        SyncHudLayoutControlsFromSettings(true, slot, HUD_EDIT_AXIS_BOTH);
        RefreshApplyButtonVisibility(g_ui.currentScreen);
        LogInfo("[Menu] HUD Layout '%s' alignment -> %s",
                kHudElementSlots[slot].iniKey, menu_text::kHudContentAlignLabels[val]);
        break;
    }
    case HUD_LAYOUT_COMBO_TIMING_ALIGN: {
        if (val >= 5u) return;
        auto newAlign = ComboIdxToTimingAlign(val);
        auto& el = hl.elements[slot];
        if (el.customized && el.align == newAlign) return;

        el.customized = true;
        el.align = newAlign;
        if (!hl.enabled) hl.enabled = true;

        NotifyHudLayoutChanged(slot, HUD_EDIT_AXIS_BOTH);
        SyncHudLayoutControlsFromSettings(true, slot, HUD_EDIT_AXIS_BOTH);
        RefreshApplyButtonVisibility(g_ui.currentScreen);
        LogInfo("[Menu] HUD Layout '%s' alignment -> %s",
                kHudElementSlots[slot].iniKey, menu_text::kHudContentAlignLabels[static_cast<size_t>(newAlign)]);
        break;
    }
    case HUD_LAYOUT_COMBO_MIRROR: {
        if (val >= HUD_MIRROR_COUNT) return;
        auto newMir = static_cast<HudMirrorMode>(val);
        auto& el = hl.elements[slot];
        if (el.customized && el.mirror == newMir) return;

        el.customized = true;
        el.mirror = newMir;
        if (!hl.enabled) hl.enabled = true;

        NotifyHudLayoutChanged(slot, HUD_EDIT_AXIS_BOTH);
        SyncHudLayoutControlsFromSettings(true, slot, HUD_EDIT_AXIS_BOTH);
        RefreshApplyButtonVisibility(g_ui.currentScreen);
        LogInfo("[Menu] HUD Layout '%s' mirror -> %s",
                kHudElementSlots[slot].iniKey, menu_text::kHudMirrorModeLabels[val]);
        break;
    }
    case HUD_LAYOUT_COMBO_TEAMMATE_INFO_MODE: {
        if (val >= HUD_TEAMMATE_MODE_COUNT) return;
        auto newMode = static_cast<HudTeammateInfoMode>(val);
        if (hl.teammateInfoMode == newMode) return;

        hl.teammateInfoMode = newMode;
        if (!hl.enabled) hl.enabled = true;

        NotifyHudLayoutChanged(-1, HUD_EDIT_AXIS_BOTH);
        SyncHudLayoutControlsFromSettings(true, -1, HUD_EDIT_AXIS_BOTH);
        RefreshApplyButtonVisibility(g_ui.currentScreen);
        LogInfo("[Menu] HUD Layout Teammate Info -> %s", menu_text::kHudTeammateInfoModeLabels[val]);
        break;
    }
    case HUD_LAYOUT_COMBO_DRIVER_ICON: {
        if (val >= HUD_DRIVER_ICON_COUNT) return;
        auto newMode = static_cast<HudDriverIconMode>(val);
        if (hl.driverIconMode == newMode) return;

        hl.driverIconMode = newMode;
        if (!hl.enabled) hl.enabled = true;

        NotifyHudLayoutChanged(-1, HUD_EDIT_AXIS_BOTH);
        SyncHudLayoutControlsFromSettings(true, -1, HUD_EDIT_AXIS_BOTH);
        RefreshApplyButtonVisibility(g_ui.currentScreen);
        LogInfo("[Menu] HUD Layout Driver Icon -> %s", menu_text::kHudDriverIconModeLabels[val]);
        break;
    }
    case HUD_LAYOUT_COMBO_MINIMAP_ICON_AUTO_SCALE: {
        bool autoScale = (val != 0);
        if (hl.minimapIconAutoScale == autoScale) return;
        hl.minimapIconAutoScale = autoScale;
        NotifyHudLayoutChanged(-1, HUD_EDIT_AXIS_BOTH);
        SyncHudLayoutControlsFromSettings(true, -1, HUD_EDIT_AXIS_BOTH);
        RefreshApplyButtonVisibility(g_ui.currentScreen);
        LogInfo("[Menu] Minimap Auto-Scale Icons -> %s", autoScale ? "ON" : "OFF");
        break;
    }
    case HUD_LAYOUT_COMBO_MINIMAP_TYPE: {
        if (val >= HUD_MINIMAP_TYPE_COUNT) return;
        auto newType = static_cast<HudMinimapType>(val);
        if (hl.minimapType == newType) return;
        hl.minimapType = newType;
        NotifyHudLayoutChanged(-1, HUD_EDIT_AXIS_BOTH);
        SyncHudLayoutControlsFromSettings(true, -1, HUD_EDIT_AXIS_BOTH);
        RefreshApplyButtonVisibility(g_ui.currentScreen);
        LogInfo("[Menu] Minimap Type -> %s", menu_text::kHudMinimapTypeLabels[val]);
        break;
    }
    case HUD_LAYOUT_COMBO_MINIMAP_AUTO_ROTATE: {
        bool autoRot = (val != 0);
        if (hl.minimapAutoRotate == autoRot) return;
        hl.minimapAutoRotate = autoRot;
        NotifyHudLayoutChanged(-1, HUD_EDIT_AXIS_BOTH);
        SyncHudLayoutControlsFromSettings(true, -1, HUD_EDIT_AXIS_BOTH);
        RefreshApplyButtonVisibility(g_ui.currentScreen);
        LogInfo("[Menu] Minimap Auto Rotate -> %s", autoRot ? "ON" : "OFF");
        break;
    }
    case HUD_LAYOUT_COMBO_CURVE_MODE: {
        if (val >= HUD_CURVE_COUNT) return;
        auto newMode = static_cast<HudCurveMode>(val);
        if (GetSettings().hudCurveMode == newMode) return;
        NotifyHudCurveModeChanged(newMode);
        SyncHudLayoutControlsFromSettings(false, -1, HUD_EDIT_AXIS_BOTH);
        RefreshApplyButtonVisibility(g_ui.currentScreen);
        LogInfo("[Menu] HUD Curve -> %s", menu_text::kHudCurveModeLabels[val]);
        break;
    }
    case HUD_LAYOUT_COMBO_PAUSE_WHILE_UNFOCUSED: {
        bool v = (val != 0);
        auto& cfg = GetSettings();
        if (cfg.pauseWhileUnfocused == v) return;
        cfg.pauseWhileUnfocused = v;
        NotifyPauseWhileUnfocusedChanged(v);
        UpdatePauseWhileUnfocusedDot(v);
        RefreshApplyButtonVisibility(g_ui.currentScreen);
        LogInfo("[Menu] Pause While Unfocused -> %s", v ? "ON" : "OFF");
        break;
    }
    case HUD_LAYOUT_COMBO_AUTOSAVE_SETTINGS: {
        bool v = (val != 0);
        auto& cfg = GetSettings();
        if (cfg.autosaveSettings == v) return;
        cfg.autosaveSettings = v;
        UpdateAutosaveSettingsDot(v);
        RefreshApplyButtonVisibility(g_ui.currentScreen);
        LogInfo("[Menu] Autosave Settings -> %s", v ? "ON" : "OFF");
        break;
    }
    case HUD_LAYOUT_COMBO_COLLISION_FIX: {
        if (val >= COLLISION_FIX_PRESET_COUNT) return;
        auto p = static_cast<CollisionFixPreset>(val);
        auto& cfg = GetSettings();
        if (cfg.collisionFix.preset == p) return;
        cfg.collisionFix.preset = p;
        UpdateCollisionFixDot(p);
        RefreshApplyButtonVisibility(g_ui.currentScreen);
        LogInfo("[Menu] AI Vehicle Collision Fix -> %s", menu_text::kCollisionFixPresetLabels[val]);
        break;
    }
    }
}

void Hook_OnHudLayoutSliderChanged(void* capture, const float* newValPtr) {
    if (g_ui.suppressLayoutCb || !capture || !newValPtr) return;
    auto kind = static_cast<HudLayoutSliderKind>(*reinterpret_cast<const uint64_t*>(capture));
    float rawVal = *newValPtr;

    auto& hl = GetSettings().hudLayout;
    const int slot = std::clamp(g_ui.selectedHudElement, 0, HUD_ELEM_COUNT - 1);

    const auto applyPosSlider = [&](HudEditAxis axis) {
        auto& el = hl.elements[slot];
        const float aspect = GetHudViewportAspectRatio();
        float minX = 0.0f, maxX = 178.0f, minY = 0.0f, maxY = 100.0f;
        GetHudElementSliderBounds(hl, slot, aspect, &minX, &maxX, &minY, &maxY);
        const bool isX = (axis == HUD_EDIT_AXIS_X);
        float& coord = isX ? el.x : el.y;
        const float v = std::round(std::clamp(rawVal, isX ? minX : minY, isX ? maxX : maxY) / kHudPosStepUnits) * kHudPosStepUnits;
        if (el.customized && std::fabs(coord - v) < 0.05f) return;
        el.customized = true;
        coord = v;
        if (!hl.enabled) hl.enabled = true;
        NotifyHudLayoutChanged(slot, axis);
        UpdateHudLayoutChangedDots();
        if (g_ui.hudLayoutEnabledToggle) {
            g_ui.suppressLayoutCb = true;
            reinterpret_cast<FnSetToggleValue>(g_exeBase + kRvaSetToggleValue)(g_ui.hudLayoutEnabledToggle, 1u);
            g_ui.suppressLayoutCb = false;
        }
        if (ShouldShowHudLayoutPreview(g_ui.currentScreen)) {
            RefreshHudLayoutPreview(g_ui.currentScreen, slot, slot, axis);
        }
        RefreshApplyButtonVisibility(g_ui.currentScreen);
    };

    const auto applyMinimapPct = [&](float& field, float minPct, float maxPct, float stepPct) {
        const float pct = std::round(std::clamp(rawVal, minPct, maxPct) / stepPct) * stepPct;
        if (std::fabs(field - pct) < 0.5f) return;
        field = pct;
        NotifyHudLayoutChanged(-1, HUD_EDIT_AXIS_BOTH);
        UpdateHudLayoutChangedDots();
        if (ShouldShowHudLayoutPreview(g_ui.currentScreen)) {
            RefreshHudLayoutPreview(g_ui.currentScreen, GetCurrentPreviewSlot());
        }
        RefreshApplyButtonVisibility(g_ui.currentScreen);
    };

    switch (kind) {
    case HUD_LAYOUT_SLIDER_GLOBAL_SCALE: {
        float pct = std::round(std::clamp(rawVal, kHudScaleMinPct, kHudScaleMaxPct) / kHudScaleStepPct) * kHudScaleStepPct;
        if (std::fabs(hl.globalScalePct - pct) < 0.5f) return;
        hl.globalScalePct = pct;
        NotifyHudLayoutChanged(-1, HUD_EDIT_AXIS_BOTH);
        SyncHudLayoutControlsFromSettings(true, -1, HUD_EDIT_AXIS_BOTH);
        RefreshApplyButtonVisibility(g_ui.currentScreen);
        break;
    }
    case HUD_LAYOUT_SLIDER_SAFE_WIDTH: {
        float pct = std::round(std::clamp(rawVal, kHudSafeZoneWidthMinPct, kHudSafeZoneMaxPct) / kHudSafeZoneStepPct) * kHudSafeZoneStepPct;
        if (std::fabs(hl.safeZoneWidthPct - pct) < 0.5f) return;
        hl.safeZoneWidthPct = pct;
        NotifyHudLayoutChanged(-1, HUD_EDIT_AXIS_BOTH);
        SyncHudLayoutControlsFromSettings(true, -1, HUD_EDIT_AXIS_BOTH);
        RefreshApplyButtonVisibility(g_ui.currentScreen);
        break;
    }
    case HUD_LAYOUT_SLIDER_SAFE_HEIGHT: {
        float pct = std::round(std::clamp(rawVal, kHudSafeZoneHeightMinPct, kHudSafeZoneMaxPct) / kHudSafeZoneStepPct) * kHudSafeZoneStepPct;
        if (std::fabs(hl.safeZoneHeightPct - pct) < 0.5f) return;
        hl.safeZoneHeightPct = pct;
        NotifyHudLayoutChanged(-1, HUD_EDIT_AXIS_BOTH);
        SyncHudLayoutControlsFromSettings(true, -1, HUD_EDIT_AXIS_BOTH);
        RefreshApplyButtonVisibility(g_ui.currentScreen);
        break;
    }
    case HUD_LAYOUT_SLIDER_POS_X:
        applyPosSlider(HUD_EDIT_AXIS_X);
        break;
    case HUD_LAYOUT_SLIDER_POS_Y:
        applyPosSlider(HUD_EDIT_AXIS_Y);
        break;
    case HUD_LAYOUT_SLIDER_ELEM_SCALE: {
        auto& el = hl.elements[slot];
        float pct = std::round(std::clamp(rawVal, kHudScaleMinPct, kHudScaleMaxPct) / kHudScaleStepPct) * kHudScaleStepPct;
        if (slot == HUD_ELEM_PROXIMITY) {
            const bool wantCustom = (std::fabs(pct - kHudScaleDefaultPct) >= 0.5f);
            if (el.customized == wantCustom && std::fabs(el.scalePct - pct) < 0.5f) return;
            el.scalePct = pct;
            el.customized = wantCustom;
        } else {
            if (el.customized && std::fabs(el.scalePct - pct) < 0.5f) return;
            el.customized = true;
            el.scalePct = pct;
            if (!hl.enabled) hl.enabled = true;
        }
        NotifyHudLayoutChanged(slot, HUD_EDIT_AXIS_BOTH);
        SyncHudLayoutControlsFromSettings(true, slot, HUD_EDIT_AXIS_BOTH);
        RefreshApplyButtonVisibility(g_ui.currentScreen);
        break;
    }
    case HUD_LAYOUT_SLIDER_MINIMAP_RADIUS:
        applyMinimapPct(hl.minimapRadiusPct, kHudMinimapRadiusMinPct, kHudMinimapRadiusMaxPct, kHudMinimapRadiusStepPct);
        break;
    case HUD_LAYOUT_SLIDER_MINIMAP_ICON_SIZE:
        applyMinimapPct(hl.minimapIconSizePct, kHudMinimapIconSizeMinPct, kHudMinimapIconSizeMaxPct, kHudMinimapIconSizeStepPct);
        break;
    case HUD_LAYOUT_SLIDER_MINIMAP_BG_OPACITY:
        applyMinimapPct(hl.minimapBgOpacityPct, kHudMinimapBgOpacityMinPct, kHudMinimapBgOpacityMaxPct, kHudMinimapBgOpacityStepPct);
        break;
    case HUD_LAYOUT_SLIDER_CURVE_STRENGTH: {
        const float pct = std::round(std::clamp(rawVal, kHudCurveStrengthMin, kHudCurveStrengthMax) / kHudCurveStrengthStep) * kHudCurveStrengthStep;
        if (std::fabs(GetSettings().hudCurveStrengthPct - pct) < 0.5f) return;
        NotifyHudCurveStrengthChanged(pct);
        UpdateHudLayoutChangedDots();
        RefreshApplyButtonVisibility(g_ui.currentScreen);
        LogInfo("[Menu] HUD Curve Strength -> %.0f%%", pct);
        break;
    }
    }
}

void* Hook_HudElemBtnFactoryInvoke(void* capture, void** pPanel, const char** pElemPath, void** pRowElem) {
    auto* cap = reinterpret_cast<uint64_t*>(capture);
    void* screen = reinterpret_cast<void*>(cap[0]);
    const int slot = static_cast<int>(cap[1]);
    if (slot < 0 || slot >= HUD_ELEM_COUNT) return nullptr;

    void* panel = pPanel ? *pPanel : nullptr;
    const char* elemPath = pElemPath ? *pElemPath : "";
    if (pRowElem && *pRowElem) {
        g_ui.osdRows.push_back(*pRowElem);
    }

    const bool isNoVanillaToggle = (slot == HUD_ELEM_OBJECTIVES ||
                                    slot == HUD_ELEM_RACECRAFT ||
                                    slot == HUD_ELEM_BANKED_RACECRAFT);
    const char* infoText = (slot == HUD_ELEM_MINIMAP)
        ? menu_text::kHudElemInfoMinimap
        : (slot == HUD_ELEM_PROXIMITY
            ? menu_text::kHudElemInfoProximity
            : (slot == HUD_ELEM_TEAMMATE_INFO
                ? menu_text::kHudElemInfoTeammateInfo
                : (isNoVanillaToggle
                    ? menu_text::kHudElemInfoNoToggle
                    : menu_text::kHudElemInfoDefault)));

    void* btn = CreateNativeButtonRowCustomInfo(
        screen, panel, elemPath, menu_text::kHudElementLabels[slot], &g_openHudElemClickVtable,
        infoText, static_cast<uint64_t>(slot), slot);
    if (btn) {
        g_ui.hudElemSubmenuBtns[slot] = btn;
        g_ui.osdWidgets.push_back(btn);
    }
    return btn;
}

void* Hook_HudLayoutBackBtnFactoryInvoke(void* capture, void** pPanel, const char** pElemPath, void** pRowElem) {
    void* screen = reinterpret_cast<void*>(reinterpret_cast<uint64_t*>(capture)[0]);
    void* panel = pPanel ? *pPanel : nullptr;
    const char* elemPath = pElemPath ? *pElemPath : "";
    void* btn = CreateNativeButtonRowCustomInfo(
        screen, panel, elemPath, menu_text::kBackToOsdLabel, &g_closeHudElemClickVtable,
        menu_text::kBackToOsdInfo);
    if (btn) {
        g_ui.hudLayoutBackBtn = btn;
        g_ui.hudElemSharedWidgets.push_back(btn);
        BindCustomNavWrap(btn, NavWrapMode::HudLayoutBackUp);
    }
    if (pRowElem && *pRowElem) {
        g_ui.hudLayoutBackRow = *pRowElem;
        g_ui.hudElemSharedRows.push_back(*pRowElem);
        SetRowVisibleAndEnabled(*pRowElem, false);
    }
    return btn;
}

void* Hook_HudLayoutResetBtnFactoryInvoke(void* capture, void** pPanel, const char** pElemPath, void** pRowElem) {
    void* screen = reinterpret_cast<void*>(reinterpret_cast<uint64_t*>(capture)[0]);
    void* panel = pPanel ? *pPanel : nullptr;
    const char* elemPath = pElemPath ? *pElemPath : "";
    void* btn = CreateNativeButtonRowCustomInfo(
        screen, panel, elemPath, menu_text::kResetToDefaultLabel, &g_resetHudLayoutElemClickVtable,
        menu_text::kResetToDefaultInfo);
    if (btn) {
        g_ui.hudLayoutResetBtn = btn;
        g_ui.hudElemSharedWidgets.push_back(btn);
    }
    if (pRowElem && *pRowElem) {
        g_ui.hudLayoutResetRow = *pRowElem;
        g_ui.hudElemSharedRows.push_back(*pRowElem);
        SetRowVisibleAndEnabled(*pRowElem, false);
    }
    return btn;
}

void* Hook_HudLayoutComboFactoryInvoke(void* capture, void** pPanel, const char** pElemPath, void** pRowElem) {
    auto* cap = reinterpret_cast<uint64_t*>(capture);
    void* screen = reinterpret_cast<void*>(cap[0]);
    auto kind = static_cast<HudLayoutComboKind>(cap[1]);
    void* panel = pPanel ? *pPanel : nullptr;
    const char* elemPath = pElemPath ? *pElemPath : "";
    void* rowElem = pRowElem ? *pRowElem : nullptr;

    const auto& hl = GetSettings().hudLayout;
    const int slot = std::clamp(g_ui.selectedHudElement, 0, HUD_ELEM_COUNT - 1);
    void* widget = nullptr;
    const bool isGlobalOsdRow = (kind == HUD_LAYOUT_COMBO_ENABLED ||
                                 kind == HUD_LAYOUT_COMBO_PREVENT_OVERLAP ||
                                 kind == HUD_LAYOUT_COMBO_PREVIEW_MODE ||
                                 kind == HUD_LAYOUT_COMBO_CURVE_MODE);
    const int hoverTag = (isGlobalOsdRow && kind != HUD_LAYOUT_COMBO_CURVE_MODE)
                             ? kPreviewHoverOverview
                             : kPreviewHoverLeave;

    switch (kind) {
    case HUD_LAYOUT_COMBO_ENABLED:
        widget = CreateNativeComboU8Row(
            screen, panel, elemPath, rowElem,
            menu_text::kHudLayoutEnabledLabel, menu_text::kOffOnLabels.data(), menu_text::kOffOnLabels.size(),
            hl.enabled ? 1u : 0u, kind,
            menu_text::kHudLayoutEnabledInfo,
            hoverTag);
        g_ui.hudLayoutEnabledToggle = widget;
        break;
    case HUD_LAYOUT_COMBO_PREVENT_OVERLAP:
        widget = CreateNativeComboU8Row(
            screen, panel, elemPath, rowElem,
            menu_text::kHudPreventOverlapLabel, menu_text::kOffOnLabels.data(), menu_text::kOffOnLabels.size(),
            hl.preventOverlap ? 1u : 0u, kind,
            menu_text::kHudPreventOverlapInfo,
            hoverTag);
        g_ui.hudLayoutOverlapToggle = widget;
        break;
    case HUD_LAYOUT_COMBO_PREVIEW_MODE:
        widget = CreateNativeComboU8Row(
            screen, panel, elemPath, rowElem,
            menu_text::kHudPreviewLabel, menu_text::kHudPreviewModeLabels.data(), menu_text::kHudPreviewModeLabels.size(),
            static_cast<uint8_t>(hl.previewMode), kind,
            menu_text::kHudPreviewInfo,
            hoverTag);
        g_ui.hudLayoutPreviewCombo = widget;
        break;
    case HUD_LAYOUT_COMBO_ANCHOR:
        widget = CreateNativeComboU8Row(
            screen, panel, elemPath, rowElem,
            menu_text::kHudAnchorLabel, menu_text::kHudAnchorLabels.data(), menu_text::kHudAnchorLabels.size(),
            static_cast<uint8_t>(hl.elements[slot].anchor), kind,
            menu_text::kHudAnchorInfo,
            hoverTag);
        g_ui.hudLayoutAnchorCombo = widget;
        break;
    case HUD_LAYOUT_COMBO_ALIGN: {
        uint8_t initVal = (hl.elements[slot].align == HUD_ALIGN_CENTER_LINE)
            ? static_cast<uint8_t>(HUD_ALIGN_CENTER)
            : static_cast<uint8_t>(hl.elements[slot].align);
        widget = CreateNativeComboU8Row(
            screen, panel, elemPath, rowElem,
            menu_text::kHudAlignLabel, menu_text::kHudAlignComboLabels.data(), menu_text::kHudAlignComboLabels.size(),
            initVal, kind,
            menu_text::kHudAlignInfo,
            hoverTag);
        g_ui.hudLayoutAlignCombo = widget;
        break;
    }
    case HUD_LAYOUT_COMBO_TIMING_ALIGN:
        widget = CreateNativeComboU8Row(
            screen, panel, elemPath, rowElem,
            menu_text::kHudAlignLabel, menu_text::kHudTimingAlignComboLabels.data(), menu_text::kHudTimingAlignComboLabels.size(),
            TimingAlignToComboIdx(hl.elements[slot].align), kind,
            menu_text::kHudTimingAlignInfo,
            hoverTag);
        g_ui.hudLayoutTimingAlignCombo = widget;
        break;
    case HUD_LAYOUT_COMBO_MIRROR:
        widget = CreateNativeComboU8Row(
            screen, panel, elemPath, rowElem,
            menu_text::kHudMirrorLabel, menu_text::kHudMirrorModeLabels.data(), menu_text::kHudMirrorModeLabels.size(),
            static_cast<uint8_t>(hl.elements[slot].mirror), kind,
            menu_text::kHudMirrorInfo,
            hoverTag);
        g_ui.hudLayoutMirrorCombo = widget;
        break;
    case HUD_LAYOUT_COMBO_TEAMMATE_INFO_MODE:
        widget = CreateNativeComboU8Row(
            screen, panel, elemPath, rowElem,
            menu_text::kHudTeammateInfoLabel, menu_text::kHudTeammateInfoModeLabels.data(), menu_text::kHudTeammateInfoModeLabels.size(),
            static_cast<uint8_t>(hl.teammateInfoMode), kind,
            menu_text::kHudTeammateInfoInfo,
            hoverTag);
        g_ui.hudLayoutTeammateInfoCombo = widget;
        break;
    case HUD_LAYOUT_COMBO_DRIVER_ICON:
        widget = CreateNativeComboU8Row(
            screen, panel, elemPath, rowElem,
            menu_text::kHudDriverIconLabel, menu_text::kHudDriverIconModeLabels.data(), menu_text::kHudDriverIconModeLabels.size(),
            static_cast<uint8_t>(hl.driverIconMode), kind,
            menu_text::kHudDriverIconInfo,
            hoverTag);
        g_ui.hudLayoutDriverIconCombo = widget;
        break;
    case HUD_LAYOUT_COMBO_MINIMAP_ICON_AUTO_SCALE:
        widget = CreateNativeComboU8Row(
            screen, panel, elemPath, rowElem,
            menu_text::kHudMinimapIconAutoScaleLabel, menu_text::kOffOnLabels.data(), menu_text::kOffOnLabels.size(),
            hl.minimapIconAutoScale ? 1u : 0u, kind,
            menu_text::kHudMinimapIconAutoScaleInfo,
            hoverTag);
        g_ui.hudLayoutMinimapIconAutoScaleToggle = widget;
        break;
    case HUD_LAYOUT_COMBO_MINIMAP_TYPE:
        widget = CreateNativeComboU8Row(
            screen, panel, elemPath, rowElem,
            menu_text::kHudMinimapTypeLabel, menu_text::kHudMinimapTypeLabels.data(), menu_text::kHudMinimapTypeLabels.size(),
            static_cast<uint8_t>(hl.minimapType), kind,
            menu_text::kHudMinimapTypeInfo,
            hoverTag);
        g_ui.hudLayoutMinimapTypeCombo = widget;
        break;
    case HUD_LAYOUT_COMBO_MINIMAP_AUTO_ROTATE:
        widget = CreateNativeComboU8Row(
            screen, panel, elemPath, rowElem,
            menu_text::kHudMinimapAutoRotateLabel, menu_text::kOffOnLabels.data(), menu_text::kOffOnLabels.size(),
            hl.minimapAutoRotate ? 1u : 0u, kind,
            menu_text::kHudMinimapAutoRotateInfo,
            hoverTag);
        g_ui.hudLayoutMinimapAutoRotateToggle = widget;
        break;
    case HUD_LAYOUT_COMBO_CURVE_MODE:
        widget = CreateNativeComboU8Row(
            screen, panel, elemPath, rowElem,
            menu_text::kHudCurveLabel, menu_text::kHudCurveModeLabels.data(), menu_text::kHudCurveModeLabels.size(),
            static_cast<uint8_t>(GetSettings().hudCurveMode), kind,
            menu_text::kHudCurveInfo,
            hoverTag);
        g_ui.hudCurveCombo = widget;
        break;
    }

    if (isGlobalOsdRow) {
        if (widget)  g_ui.osdWidgets.push_back(widget);
        if (rowElem) g_ui.osdRows.push_back(rowElem);
    } else if (kind == HUD_LAYOUT_COMBO_ALIGN) {
        if (rowElem) {
            g_ui.hudLayoutAlignRow = rowElem;
            SetRowVisibleAndEnabled(rowElem, false);
        }
    } else if (kind == HUD_LAYOUT_COMBO_TIMING_ALIGN) {
        if (rowElem) {
            g_ui.hudLayoutTimingAlignRow = rowElem;
            SetRowVisibleAndEnabled(rowElem, false);
        }
    } else if (kind == HUD_LAYOUT_COMBO_MIRROR) {
        if (rowElem) {
            g_ui.hudLayoutMirrorRow = rowElem;
            SetRowVisibleAndEnabled(rowElem, false);
        }
    } else if (kind == HUD_LAYOUT_COMBO_TEAMMATE_INFO_MODE) {
        if (rowElem) {
            g_ui.hudLayoutTeammateInfoRow = rowElem;
            SetRowVisibleAndEnabled(rowElem, false);
        }
    } else if (kind == HUD_LAYOUT_COMBO_DRIVER_ICON) {
        if (rowElem) {
            g_ui.hudLayoutDriverIconRow = rowElem;
            SetRowVisibleAndEnabled(rowElem, false);
        }
    } else if (kind == HUD_LAYOUT_COMBO_MINIMAP_ICON_AUTO_SCALE) {
        if (rowElem) {
            g_ui.hudLayoutMinimapIconAutoScaleRow = rowElem;
            SetRowVisibleAndEnabled(rowElem, false);
        }
    } else if (kind == HUD_LAYOUT_COMBO_MINIMAP_TYPE) {
        if (rowElem) {
            g_ui.hudLayoutMinimapTypeRow = rowElem;
            SetRowVisibleAndEnabled(rowElem, false);
        }
    } else if (kind == HUD_LAYOUT_COMBO_MINIMAP_AUTO_ROTATE) {
        if (rowElem) {
            g_ui.hudLayoutMinimapAutoRotateRow = rowElem;
            SetRowVisibleAndEnabled(rowElem, false);
        }
    } else {
        if (widget)  g_ui.hudElemSharedWidgets.push_back(widget);
        if (rowElem) {
            g_ui.hudElemSharedRows.push_back(rowElem);
            SetRowVisibleAndEnabled(rowElem, false);
        }
    }
    return widget;
}

void* Hook_HudLayoutSliderFactoryInvoke(void* capture, void** pPanel, const char** pElemPath, void** pRowElem) {
    auto* cap = reinterpret_cast<uint64_t*>(capture);
    void* screen = reinterpret_cast<void*>(cap[0]);
    auto kind = static_cast<HudLayoutSliderKind>(cap[1]);
    void* panel = pPanel ? *pPanel : nullptr;
    const char* elemPath = pElemPath ? *pElemPath : "";

    auto fnFindElem        = reinterpret_cast<FnFindElementByPath>(g_exeBase + kRvaFindElementByPath);
    auto fnGetRoot         = reinterpret_cast<FnGetRootElement>(g_exeBase + kRvaGetRootElement);
    auto fnConstructSlider = reinterpret_cast<FnConstructSlider>(g_exeBase + kRvaConstructSlider);
    auto fnAttachWidget    = reinterpret_cast<FnAttachWidget>(g_exeBase + kRvaAttachWidget);
    auto fnSetSliderCb     = reinterpret_cast<FnSetSliderCallback>(g_exeBase + kRvaSetSliderCallback);
    auto fnSetSliderVal    = reinterpret_cast<FnSetSliderValue>(g_exeBase + kRvaSetSliderValue);
    auto fnGetAlloc        = reinterpret_cast<FnGetUiAllocator>(g_exeBase + kRvaGetUiAllocator);

    uint64_t elemBuf[8] = {};
    void** elemSlot = (elemPath && elemPath[0])
                          ? fnFindElem(panel, reinterpret_cast<void**>(elemBuf), elemPath)
                          : fnGetRoot(panel, reinterpret_cast<void**>(elemBuf));
    void* resolvedElem = elemSlot ? *elemSlot : nullptr;
    if (!resolvedElem) {
        LogWarn("[Menu] Failed to resolve HUD Layout slider element (kind=%llu)", static_cast<unsigned long long>(kind));
        return nullptr;
    }

    const auto& hl = GetSettings().hudLayout;
    const int slot = std::clamp(g_ui.selectedHudElement, 0, HUD_ELEM_COUNT - 1);

    SliderDesc desc{};
    const char* label = "";
    const char* infoText = "";
    float initVal = 0.0f;

    switch (kind) {
    case HUD_LAYOUT_SLIDER_GLOBAL_SCALE:
        desc.minVal = kHudScaleMinPct;
        desc.maxVal = kHudScaleMaxPct;
        desc.step   = kHudScaleStepPct;
        desc.formatter.vtable = &g_hudScaleFormatterVtable;
        label    = menu_text::kHudGlobalScaleLabel;
        infoText = menu_text::kHudGlobalScaleInfo;
        initVal  = hl.globalScalePct;
        break;
    case HUD_LAYOUT_SLIDER_SAFE_WIDTH:
        desc.minVal = kHudSafeZoneWidthMinPct;
        desc.maxVal = kHudSafeZoneMaxPct;
        desc.step   = kHudSafeZoneStepPct;
        desc.formatter.vtable = &g_hudScaleFormatterVtable;
        label    = menu_text::kHudSafeZoneWidthLabel;
        infoText = menu_text::kHudSafeZoneWidthInfo;
        initVal  = hl.safeZoneWidthPct;
        break;
    case HUD_LAYOUT_SLIDER_SAFE_HEIGHT:
        desc.minVal = kHudSafeZoneHeightMinPct;
        desc.maxVal = kHudSafeZoneMaxPct;
        desc.step   = kHudSafeZoneStepPct;
        desc.formatter.vtable = &g_hudScaleFormatterVtable;
        label    = menu_text::kHudSafeZoneHeightLabel;
        infoText = menu_text::kHudSafeZoneHeightInfo;
        initVal  = hl.safeZoneHeightPct;
        break;
    case HUD_LAYOUT_SLIDER_POS_X: {
        float minX = 0.0f, maxX = 178.0f;
        GetHudElementSliderBounds(hl, slot, GetHudViewportAspectRatio(), &minX, &maxX, nullptr, nullptr);
        desc.minVal = minX;
        desc.maxVal = maxX;
        desc.step   = kHudPosStepUnits;
        desc.formatter.vtable = &g_hudPosFormatterVtable;
        label    = menu_text::kHudPosXLabel;
        infoText = menu_text::kHudPosXInfo;
        initVal  = std::clamp(hl.elements[slot].x, minX, maxX);
        break;
    }
    case HUD_LAYOUT_SLIDER_POS_Y: {
        float minY = 0.0f, maxY = 100.0f;
        GetHudElementSliderBounds(hl, slot, GetHudViewportAspectRatio(), nullptr, nullptr, &minY, &maxY);
        desc.minVal = minY;
        desc.maxVal = maxY;
        desc.step   = kHudPosStepUnits;
        desc.formatter.vtable = &g_hudPosFormatterVtable;
        label    = menu_text::kHudPosYLabel;
        infoText = menu_text::kHudPosYInfo;
        initVal  = std::clamp(hl.elements[slot].y, minY, maxY);
        break;
    }
    case HUD_LAYOUT_SLIDER_ELEM_SCALE:
        desc.minVal = kHudScaleMinPct;
        desc.maxVal = kHudScaleMaxPct;
        desc.step   = kHudScaleStepPct;
        desc.formatter.vtable = &g_hudScaleFormatterVtable;
        label    = menu_text::kHudElemScaleLabel;
        infoText = menu_text::kHudElemScaleInfo;
        initVal  = hl.elements[slot].scalePct;
        break;
    case HUD_LAYOUT_SLIDER_MINIMAP_RADIUS:
        desc.minVal = kHudMinimapRadiusMinPct;
        desc.maxVal = kHudMinimapRadiusMaxPct;
        desc.step   = kHudMinimapRadiusStepPct;
        desc.formatter.vtable = &g_hudScaleFormatterVtable;
        label    = menu_text::kHudMinimapRadiusLabel;
        infoText = menu_text::kHudMinimapRadiusInfo;
        initVal  = hl.minimapRadiusPct;
        break;
    case HUD_LAYOUT_SLIDER_MINIMAP_ICON_SIZE:
        desc.minVal = kHudMinimapIconSizeMinPct;
        desc.maxVal = kHudMinimapIconSizeMaxPct;
        desc.step   = kHudMinimapIconSizeStepPct;
        desc.formatter.vtable = &g_hudScaleFormatterVtable;
        label    = menu_text::kHudMinimapIconSizeLabel;
        infoText = menu_text::kHudMinimapIconSizeInfo;
        initVal  = hl.minimapIconSizePct;
        break;
    case HUD_LAYOUT_SLIDER_MINIMAP_BG_OPACITY:
        desc.minVal = kHudMinimapBgOpacityMinPct;
        desc.maxVal = kHudMinimapBgOpacityMaxPct;
        desc.step   = kHudMinimapBgOpacityStepPct;
        desc.formatter.vtable = &g_hudScaleFormatterVtable;
        label    = menu_text::kHudMinimapBgOpacityLabel;
        infoText = menu_text::kHudMinimapBgOpacityInfo;
        initVal  = hl.minimapBgOpacityPct;
        break;
    case HUD_LAYOUT_SLIDER_CURVE_STRENGTH:
        desc.minVal = kHudCurveStrengthMin;
        desc.maxVal = kHudCurveStrengthMax;
        desc.step   = kHudCurveStrengthStep;
        desc.formatter.vtable = &g_hudScaleFormatterVtable;
        label    = menu_text::kHudCurveStrengthLabel;
        infoText = menu_text::kHudCurveStrengthInfo;
        initVal  = GetSettings().hudCurveStrengthPct;
        break;
    }

    void* uniqueSlider = nullptr;
    void** retPtr = fnConstructSlider(&uniqueSlider, &resolvedElem, &desc);
    void* rawSlider = retPtr ? *retPtr : nullptr;
    if (retPtr) *retPtr = nullptr;

    if (uniqueSlider != nullptr) {
        void* alloc = fnGetAlloc();
        if (alloc) {
            auto** objVt = *reinterpret_cast<void***>(uniqueSlider);
            using FnDtor = void(*)(void*, int);
            reinterpret_cast<FnDtor>(objVt[1])(uniqueSlider, 0);
            auto** allocVt = *reinterpret_cast<void***>(alloc);
            using FnFree = void(*)(void*, void*);
            reinterpret_cast<FnFree>(allocVt[2])(alloc, uniqueSlider);
        }
    }
    if (!rawSlider) return nullptr;

    void* slider = fnAttachWidget(panel, &rawSlider);
    if (!slider) return nullptr;

    switch (kind) {
    case HUD_LAYOUT_SLIDER_GLOBAL_SCALE:   g_ui.hudLayoutGlobalScaleSlider   = slider; break;
    case HUD_LAYOUT_SLIDER_SAFE_WIDTH:     g_ui.hudLayoutSafeWidthSlider     = slider; break;
    case HUD_LAYOUT_SLIDER_SAFE_HEIGHT:    g_ui.hudLayoutSafeHeightSlider    = slider; break;
    case HUD_LAYOUT_SLIDER_POS_X:          g_ui.hudLayoutPosXSlider          = slider; break;
    case HUD_LAYOUT_SLIDER_POS_Y:          g_ui.hudLayoutPosYSlider          = slider; break;
    case HUD_LAYOUT_SLIDER_ELEM_SCALE:     g_ui.hudLayoutElemScaleSlider     = slider; break;
    case HUD_LAYOUT_SLIDER_MINIMAP_RADIUS:     g_ui.hudLayoutMinimapRadiusSlider    = slider; break;
    case HUD_LAYOUT_SLIDER_MINIMAP_ICON_SIZE:  g_ui.hudLayoutMinimapIconSizeSlider  = slider; break;
    case HUD_LAYOUT_SLIDER_MINIMAP_BG_OPACITY: g_ui.hudLayoutMinimapBgOpacitySlider = slider; break;
    case HUD_LAYOUT_SLIDER_CURVE_STRENGTH:     g_ui.hudCurveStrengthSlider         = slider; break;
    }

    CmuiFunc onChanged{};
    onChanged.vtable = &g_hudLayoutSliderChangedVtable;
    onChanged.capture[0] = static_cast<uint64_t>(kind);
    fnSetSliderCb(slider, &onChanged);

    SetWidgetLabelText(slider, kOffSliderLabelObj, label);

    const bool isGlobalOsdRow = (kind == HUD_LAYOUT_SLIDER_GLOBAL_SCALE ||
                                 kind == HUD_LAYOUT_SLIDER_SAFE_WIDTH ||
                                 kind == HUD_LAYOUT_SLIDER_SAFE_HEIGHT ||
                                 kind == HUD_LAYOUT_SLIDER_CURVE_STRENGTH);
    const int hoverTag = (isGlobalOsdRow && kind != HUD_LAYOUT_SLIDER_CURVE_STRENGTH)
                             ? kPreviewHoverOverview
                             : kPreviewHoverLeave;

    BindCustomHoverInfo(screen, slider, infoText, nullptr, hoverTag);
    BindSliderChildrenCustomHoverInfo(screen, slider, infoText, hoverTag);

    g_ui.suppressLayoutCb = true;
    fnSetSliderVal(slider, initVal);
    g_ui.suppressLayoutCb = false;
    reinterpret_cast<FnUiSetBool>(g_exeBase + kRvaSetChangedOptionVis)(slider, 0);

    if (kind == HUD_LAYOUT_SLIDER_CURVE_STRENGTH) {
        g_ui.osdWidgets.push_back(slider);
        if (pRowElem && *pRowElem) {
            g_ui.hudCurveStrengthRow = *pRowElem;
            g_ui.osdRows.push_back(*pRowElem);
            SetRowVisibleAndEnabled(*pRowElem, GetSettings().hudCurveMode != HUD_CURVE_OFF);
        }
    } else if (isGlobalOsdRow) {
        g_ui.osdWidgets.push_back(slider);
        if (pRowElem && *pRowElem) {
            g_ui.osdRows.push_back(*pRowElem);
        }
    } else if (kind == HUD_LAYOUT_SLIDER_MINIMAP_RADIUS) {
        if (pRowElem && *pRowElem) {
            g_ui.hudLayoutMinimapRadiusRow = *pRowElem;
            SetRowVisibleAndEnabled(*pRowElem, false);
        }
    } else if (kind == HUD_LAYOUT_SLIDER_MINIMAP_ICON_SIZE) {
        if (pRowElem && *pRowElem) {
            g_ui.hudLayoutMinimapIconSizeRow = *pRowElem;
            SetRowVisibleAndEnabled(*pRowElem, false);
        }
    } else if (kind == HUD_LAYOUT_SLIDER_MINIMAP_BG_OPACITY) {
        if (pRowElem && *pRowElem) {
            g_ui.hudLayoutMinimapBgOpacityRow = *pRowElem;
            SetRowVisibleAndEnabled(*pRowElem, false);
        }
    } else {
        g_ui.hudElemSharedWidgets.push_back(slider);
        if (pRowElem && *pRowElem) {
            if (kind == HUD_LAYOUT_SLIDER_ELEM_SCALE) {
                g_ui.hudLayoutElemScaleRow = *pRowElem;
            }
            g_ui.hudElemSharedRows.push_back(*pRowElem);
            SetRowVisibleAndEnabled(*pRowElem, false);
        }
    }
    return slider;
}

void InstallGameplayVtableHook(void* screen);

void InjectGameplayFovSubmenuIntoConfig(SmartScreenConfig* cfg, void* screen) {
    if (!cfg || !screen) return;
    if (!cfg->infoPanelName || std::strcmp(cfg->infoPanelName, "options_info_panel") != 0) {
        return;
    }
    if (!cfg->tabsBegin || !cfg->tabsEnd || cfg->tabsEnd <= cfg->tabsBegin) {
        return;
    }
    ptrdiff_t tabCount = cfg->tabsEnd - cfg->tabsBegin;
    if (tabCount < 1 || tabCount > 8) {
        return;
    }

    TabEntry& gameplayTab = cfg->tabsBegin[kTabIdxGameplay];
    if (!gameplayTab.begin || !gameplayTab.end || gameplayTab.end <= gameplayTab.begin) {
        return;
    }
    ptrdiff_t rowCount = gameplayTab.end - gameplayTab.begin;
    if (rowCount < 1 || rowCount > 32) {
        return;
    }

    auto* vanillaFovVtable = reinterpret_cast<CmuiFuncVtable*>(g_exeBase + kRvaSrVanillaFovVTable);
    int fovRowIdx = -1;
    for (ptrdiff_t i = 0; i < rowCount; ++i) {
        if (gameplayTab.begin[i].factory.vtable == vanillaFovVtable) {
            fovRowIdx = static_cast<int>(i);
            break;
        }
    }
    if (fovRowIdx < 0) {
        // Already patched or not the Gameplay Options SmartScreen
        return;
    }

    LogInfo("[Menu] Intercepted Options -> Gameplay (tabs=%td, gameplayRows=%td, vanillaFovIdx=%d). Injecting sub-menu...",
            tabCount, rowCount, fovRowIdx);

    g_ui.Reset(screen);
    InstallGameplayVtableHook(screen);
    g_ui.expectedGameplayCount = rowCount + 3;
    SnapshotSavedFovs();
    ResetOptionsComboUiForScreen(screen);
    ResetHudLayoutPreviewForScreen(screen);
    WrapSmartScreenComboTabs(screen, cfg, 1);

    // 1. Replace vanilla FOV slider entry with our "Field of View" button,
    //    and spy on the other Gameplay rows so we can hide/show them cleanly when toggling sub-menu.
    for (ptrdiff_t i = 0; i < rowCount; ++i) {
        WidgetEntry& entry = gameplayTab.begin[i];
        if (i == fovRowIdx) {
            entry.widgetType = kWidgetTypeButton;
            entry.factory.vtable = &g_fovSubmenuBtnFactoryVtable;
        } else {
            entry.factory.capture[1] = reinterpret_cast<uint64_t>(entry.factory.vtable);
            entry.factory.vtable = &g_gameplayRowSpyVtable;
        }
    }

    // 2. Append "Pause While Unfocused" & "Autosave Settings" toggles to Tab 0, followed by "< Back (Gameplay)" + 7 per-camera FOV sliders
    auto fnAddWidget = reinterpret_cast<FnAddSmartScreenWidget>(g_exeBase + kRvaAddSmartScreenWidget);

    CmuiFunc pauseUnfocusedFn{};
    pauseUnfocusedFn.vtable = &g_pauseUnfocusedFactoryVtable;
    pauseUnfocusedFn.capture[0] = reinterpret_cast<uint64_t>(screen);
    fnAddWidget(cfg, kTabIdxGameplay, kWidgetTypeCombo, &pauseUnfocusedFn);

    CmuiFunc autosaveSettingsFn{};
    autosaveSettingsFn.vtable = &g_autosaveSettingsFactoryVtable;
    autosaveSettingsFn.capture[0] = reinterpret_cast<uint64_t>(screen);
    fnAddWidget(cfg, kTabIdxGameplay, kWidgetTypeCombo, &autosaveSettingsFn);

    CmuiFunc collisionFixFn{};
    collisionFixFn.vtable = &g_collisionFixFactoryVtable;
    collisionFixFn.capture[0] = reinterpret_cast<uint64_t>(screen);
    fnAddWidget(cfg, kTabIdxGameplay, kWidgetTypeCombo, &collisionFixFn);

    CmuiFunc backFn{};
    backFn.vtable = &g_backBtnFactoryVtable;
    backFn.capture[0] = reinterpret_cast<uint64_t>(screen);
    fnAddWidget(cfg, kTabIdxGameplay, kWidgetTypeButton, &backFn);

    for (int slot = 0; slot < CAM_COUNT; ++slot) {
        CmuiFunc sliderFn{};
        sliderFn.vtable = &g_camSliderFactoryVtable;
        sliderFn.capture[0] = reinterpret_cast<uint64_t>(screen);
        sliderFn.capture[1] = static_cast<uint64_t>(slot);
        fnAddWidget(cfg, kTabIdxGameplay, kWidgetTypeSlider, &sliderFn);
    }

    LogInfo("[Menu] Injected 1 sub-menu button + 1 back button + %d camera FOV sliders into Options -> Gameplay.", CAM_COUNT);

    // 3. Inject "HUD Motion", global HUD Layout controls, and per-element submenus into Tab 2 (On-Screen Display)
    if (tabCount > kTabIdxOsd) {
        ptrdiff_t origOsdRows = 0;
        if (cfg->tabsBegin[kTabIdxOsd].begin && cfg->tabsBegin[kTabIdxOsd].end &&
            cfg->tabsBegin[kTabIdxOsd].end >= cfg->tabsBegin[kTabIdxOsd].begin) {
            origOsdRows = cfg->tabsBegin[kTabIdxOsd].end - cfg->tabsBegin[kTabIdxOsd].begin;
        }

        // Append all new Tab 2 entries FIRST so vector reallocation completes before reordering/wrapping:
        constexpr ptrdiff_t kSharedElemCtrlCount = 16; // TeammateInfoMode, DriverIcon, Anchor, Align, TimingAlign, Mirror, PosX, PosY, Scale, MinimapType, AutoRotate, BgOpacity, Radius, IconSize, AutoScaleIcons, Reset
        constexpr ptrdiff_t kAddedOsdEntries     = 1 + 2 + 6 + HUD_ELEM_COUNT + 6 + 1 + kSharedElemCtrlCount;
        const ptrdiff_t idxMotionBtn  = origOsdRows;
        const ptrdiff_t idxCurveCtrls = idxMotionBtn + 1;
        const ptrdiff_t idxGlobals    = idxCurveCtrls + 2;
        const ptrdiff_t idxElemBtns   = idxGlobals + 6;
        const ptrdiff_t idxMotionSub  = idxElemBtns + HUD_ELEM_COUNT;
        const ptrdiff_t idxElemBack   = idxMotionSub + 6;
        const ptrdiff_t idxElemShared = idxElemBack + 1;

        auto addLayoutCombo = [&](HudLayoutComboKind kind) {
            CmuiFunc fn{};
            fn.vtable = &g_hudLayoutComboFactoryVtable;
            fn.capture[0] = reinterpret_cast<uint64_t>(screen);
            fn.capture[1] = static_cast<uint64_t>(kind);
            fnAddWidget(cfg, kTabIdxOsd, kWidgetTypeCombo, &fn);
        };
        auto addLayoutSlider = [&](HudLayoutSliderKind kind) {
            CmuiFunc fn{};
            fn.vtable = &g_hudLayoutSliderFactoryVtable;
            fn.capture[0] = reinterpret_cast<uint64_t>(screen);
            fn.capture[1] = static_cast<uint64_t>(kind);
            fnAddWidget(cfg, kTabIdxOsd, kWidgetTypeSlider, &fn);
        };

        // 3a. HUD Motion button + HUD Curve controls
        CmuiFunc hudMotionBtnFn{};
        hudMotionBtnFn.vtable = &g_hudMotionBtnFactoryVtable;
        hudMotionBtnFn.capture[0] = reinterpret_cast<uint64_t>(screen);
        fnAddWidget(cfg, kTabIdxOsd, kWidgetTypeButton, &hudMotionBtnFn);

        addLayoutCombo(HUD_LAYOUT_COMBO_CURVE_MODE);
        addLayoutSlider(HUD_LAYOUT_SLIDER_CURVE_STRENGTH);

        // 3b. 6 global HUD Layout controls (live directly on main OSD tab)
        addLayoutCombo(HUD_LAYOUT_COMBO_ENABLED);
        addLayoutSlider(HUD_LAYOUT_SLIDER_GLOBAL_SCALE);
        addLayoutSlider(HUD_LAYOUT_SLIDER_SAFE_WIDTH);
        addLayoutSlider(HUD_LAYOUT_SLIDER_SAFE_HEIGHT);
        addLayoutCombo(HUD_LAYOUT_COMBO_PREVENT_OVERLAP);
        addLayoutCombo(HUD_LAYOUT_COMBO_PREVIEW_MODE);

        // 3c. 13 per-element submenu buttons (in HudElementSlot 0..12 order; reordered clockwise below)
        for (int slot = 0; slot < HUD_ELEM_COUNT; ++slot) {
            CmuiFunc elemBtnFn{};
            elemBtnFn.vtable = &g_hudElemBtnFactoryVtable;
            elemBtnFn.capture[0] = reinterpret_cast<uint64_t>(screen);
            elemBtnFn.capture[1] = static_cast<uint64_t>(slot);
            fnAddWidget(cfg, kTabIdxOsd, kWidgetTypeButton, &elemBtnFn);
        }

        // 3d. Hidden HUD Motion submenu rows (< Back, 4 sliders, Rotation)
        CmuiFunc hudMotionBackFn{};
        hudMotionBackFn.vtable = &g_hudMotionBackBtnFactoryVtable;
        hudMotionBackFn.capture[0] = reinterpret_cast<uint64_t>(screen);
        fnAddWidget(cfg, kTabIdxOsd, kWidgetTypeButton, &hudMotionBackFn);

        for (int slot = 0; slot < HUD_MOTION_COUNT; ++slot) {
            CmuiFunc sliderFn{};
            sliderFn.vtable = &g_hudMotionSliderFactoryVtable;
            sliderFn.capture[0] = reinterpret_cast<uint64_t>(screen);
            sliderFn.capture[1] = static_cast<uint64_t>(slot);
            fnAddWidget(cfg, kTabIdxOsd, kWidgetTypeSlider, &sliderFn);
        }

        {
            EngineUiString label{};
            static_assert(sizeof(menu_text::kHudMotionRollLabel) <= sizeof(label.buf), "Label must fit inline SSO buffer (<16 chars)");
            std::memcpy(label.buf, menu_text::kHudMotionRollLabel, sizeof(menu_text::kHudMotionRollLabel));
            label.size = sizeof(menu_text::kHudMotionRollLabel) - 1;
            label.cap = 15;

            CmuiFunc onChanged{};
            onChanged.vtable = &g_hudMotionRollChangedVtable;
            onChanged.capture[0] = reinterpret_cast<uint64_t>(screen);

            CmuiFunc postCreate{};
            postCreate.vtable = &g_hudMotionRollPostCreateVtable;
            postCreate.capture[0] = reinterpret_cast<uint64_t>(screen);

            auto fnAddToggle = reinterpret_cast<FnAddSmartScreenBoolToggle>(g_exeBase + kRvaAddSmartScreenBoolToggle);
            fnAddToggle(screen, &g_ui.hudMotionRollToggle, static_cast<uint8_t>(kTabIdxOsd), cfg, &label, &onChanged, &postCreate);

            TabEntry& tab = cfg->tabsBegin[kTabIdxOsd];
            if (tab.end && tab.end > tab.begin) {
                WidgetEntry& rollEntry = tab.end[-1];
                if (rollEntry.factory.vtable && rollEntry.factory.vtable != &g_hudMotionRollSpyVtable) {
                    rollEntry.factory.capture[7] = reinterpret_cast<uint64_t>(rollEntry.factory.vtable);
                    rollEntry.factory.vtable = &g_hudMotionRollSpyVtable;
                }
            }
        }

        // 3e. Hidden Per-Element submenu rows (< Back, Teammate Info, Driver Icon, Anchor, Alignment,
        //     Timing Alignment, Mirror, PosX, PosY, Scale, Minimap Type/Rotate/Opacity/Radius/IconSize/AutoScale, Reset)
        CmuiFunc layoutBackFn{};
        layoutBackFn.vtable = &g_hudLayoutBackBtnFactoryVtable;
        layoutBackFn.capture[0] = reinterpret_cast<uint64_t>(screen);
        fnAddWidget(cfg, kTabIdxOsd, kWidgetTypeButton, &layoutBackFn);

        addLayoutCombo(HUD_LAYOUT_COMBO_TEAMMATE_INFO_MODE);
        addLayoutCombo(HUD_LAYOUT_COMBO_DRIVER_ICON);
        addLayoutCombo(HUD_LAYOUT_COMBO_ANCHOR);
        addLayoutCombo(HUD_LAYOUT_COMBO_ALIGN);
        addLayoutCombo(HUD_LAYOUT_COMBO_TIMING_ALIGN);
        addLayoutCombo(HUD_LAYOUT_COMBO_MIRROR);
        addLayoutSlider(HUD_LAYOUT_SLIDER_POS_X);
        addLayoutSlider(HUD_LAYOUT_SLIDER_POS_Y);
        addLayoutSlider(HUD_LAYOUT_SLIDER_ELEM_SCALE);
        addLayoutCombo(HUD_LAYOUT_COMBO_MINIMAP_TYPE);
        addLayoutCombo(HUD_LAYOUT_COMBO_MINIMAP_AUTO_ROTATE);
        addLayoutSlider(HUD_LAYOUT_SLIDER_MINIMAP_BG_OPACITY);
        addLayoutSlider(HUD_LAYOUT_SLIDER_MINIMAP_RADIUS);
        addLayoutSlider(HUD_LAYOUT_SLIDER_MINIMAP_ICON_SIZE);
        addLayoutCombo(HUD_LAYOUT_COMBO_MINIMAP_ICON_AUTO_SCALE);

        CmuiFunc layoutResetFn{};
        layoutResetFn.vtable = &g_hudLayoutResetBtnFactoryVtable;
        layoutResetFn.capture[0] = reinterpret_cast<uint64_t>(screen);
        fnAddWidget(cfg, kTabIdxOsd, kWidgetTypeButton, &layoutResetFn);

        static constexpr HudElementSlot kOsdElementOrder[HUD_ELEM_COUNT] = {
            HUD_ELEM_RACE_POSITIONS,     // Top Left
            HUD_ELEM_PROXIMITY,          // Top Center
            HUD_ELEM_DRIFT_SCORE,        // Top Center
            HUD_ELEM_RACECRAFT,          // Top Center
            HUD_ELEM_MESSAGES,           // Top Center
            HUD_ELEM_TIMING,             // Top Right
            HUD_ELEM_BANKED_RACECRAFT,   // Top Right
            HUD_ELEM_SPEEDOMETER,        // Bottom Right
            HUD_ELEM_FLASHBACK_COUNTER,  // Bottom Left (lowest)
            HUD_ELEM_TEAMMATE_CONTROLS,  // Bottom Left (middle)
            HUD_ELEM_TEAMMATE_INFO,      // Bottom Left
            HUD_ELEM_MINIMAP,            // Bottom Left (upper)
            HUD_ELEM_OBJECTIVES,         // Center Left
        };
        auto applyTabWidgetOrder = [](TabEntry& tab, const std::vector<ptrdiff_t>& order, ptrdiff_t total) {
            if (static_cast<ptrdiff_t>(order.size()) != total) return;
            std::vector<WidgetEntry> tmp(static_cast<size_t>(total));
            for (ptrdiff_t i = 0; i < total; ++i) {
                MoveWidgetEntry(tmp[static_cast<size_t>(i)], tab.begin[order[static_cast<size_t>(i)]]);
            }
            for (ptrdiff_t i = 0; i < total; ++i) {
                MoveWidgetEntry(tab.begin[i], tmp[static_cast<size_t>(i)]);
            }
        };

        // 3f. Reorder Tab 2 entries: "Visibility" (renamed vanilla "Full") at top, followed by HUD Motion,
        //     6 global HUD Layout controls, HUD element submenus clockwise starting from Top Left,
        //     remaining vanilla OSD options, and hidden submenu pools.
        TabEntry& osdTab = cfg->tabsBegin[kTabIdxOsd];
        const ptrdiff_t total = (osdTab.begin && osdTab.end) ? (osdTab.end - osdTab.begin) : 0;
        if (origOsdRows == 16 && total == origOsdRows + kAddedOsdEntries) {
            static constexpr struct { ptrdiff_t vanillaIdx; HudElementSlot slot; } kMovedVanillaToggles[] = {
                { 1,  HUD_ELEM_MINIMAP },
                { 3,  HUD_ELEM_SPEEDOMETER },
                { 4,  HUD_ELEM_TIMING },
                { 5,  HUD_ELEM_RACE_POSITIONS },
                { 7,  HUD_ELEM_MESSAGES },
                { 9,  HUD_ELEM_PROXIMITY },
                { 10, HUD_ELEM_FLASHBACK_COUNTER },
                { 11, HUD_ELEM_TEAMMATE_CONTROLS },
                { 12, HUD_ELEM_DRIFT_SCORE },
            };
            static constexpr ptrdiff_t kKeptVanillaIndices[] = { 0, 2, 6, 8, 13, 14, 15 };

            for (const auto& m : kMovedVanillaToggles) {
                WidgetEntry& entry = osdTab.begin[m.vanillaIdx];
                if (entry.factory.vtable && entry.factory.vtable != &g_osdMovedToggleSpyVtable) {
                    entry.factory.capture[6] = static_cast<uint64_t>(m.slot);
                    entry.factory.capture[7] = reinterpret_cast<uint64_t>(entry.factory.vtable);
                    entry.factory.vtable = &g_osdMovedToggleSpyVtable;
                }
            }
            for (ptrdiff_t idx : kKeptVanillaIndices) {
                WidgetEntry& entry = osdTab.begin[idx];
                if (entry.factory.vtable && entry.factory.vtable != &g_osdRowSpyVtable) {
                    entry.factory.capture[7] = reinterpret_cast<uint64_t>(entry.factory.vtable);
                    entry.factory.vtable = &g_osdRowSpyVtable;
                }
            }
            g_ui.expectedOsdCount = static_cast<ptrdiff_t>(std::size(kKeptVanillaIndices));

            std::vector<ptrdiff_t> order;
            order.reserve(static_cast<size_t>(total));

            // Main OSD tab rows:
            //   1. Visibility (renamed vanilla "Full" master combo) at very top
            order.push_back(0);
            //   2. HUD Motion + HUD Curve controls + 6 global HUD Layout controls
            order.push_back(idxMotionBtn);
            order.push_back(idxCurveCtrls);
            order.push_back(idxCurveCtrls + 1);
            for (ptrdiff_t i = 0; i < 6; ++i) order.push_back(idxGlobals + i);
            //   3. HUD element submenus in clockwise screen order starting from Top Left
            for (HudElementSlot s : kOsdElementOrder) order.push_back(idxElemBtns + s);
            //   4. Remaining non-element vanilla OSD rows (ending with Notification Duration -> OsdBottomDown)
            order.push_back(2);                                         // Driver Tags
            order.push_back(6);                                         // Notifications
            order.push_back(8);                                         // Rear View Mirror
            order.push_back(13);                                        // Screen Filters
            order.push_back(14);                                        // Gameplay Notifications
            order.push_back(15);                                        // Notification Duration

            // Hidden HUD Motion submenu (6 rows)
            for (ptrdiff_t i = 0; i < 6; ++i) order.push_back(idxMotionSub + i);

            // Hidden Per-Element submenu pool (< Back, 9 moved vanilla toggles, 16 shared controls)
            order.push_back(idxElemBack);
            for (const auto& m : kMovedVanillaToggles) order.push_back(m.vanillaIdx);
            for (ptrdiff_t i = 0; i < kSharedElemCtrlCount; ++i) order.push_back(idxElemShared + i);

            applyTabWidgetOrder(osdTab, order, total);
        } else if (origOsdRows > 0 && total == origOsdRows + kAddedOsdEntries) {
            // Fallback if vanilla OSD row count ever differs from 16: keep all vanilla rows on OSD tab
            g_ui.expectedOsdCount = origOsdRows;
            for (ptrdiff_t i = 0; i < origOsdRows; ++i) {
                WidgetEntry& entry = osdTab.begin[i];
                if (entry.factory.vtable && entry.factory.vtable != &g_osdRowSpyVtable) {
                    entry.factory.capture[7] = reinterpret_cast<uint64_t>(entry.factory.vtable);
                    entry.factory.vtable = &g_osdRowSpyVtable;
                }
            }
            std::vector<ptrdiff_t> order;
            order.reserve(static_cast<size_t>(total));
            order.push_back(0);
            order.push_back(idxMotionBtn);
            order.push_back(idxCurveCtrls);
            order.push_back(idxCurveCtrls + 1);
            for (ptrdiff_t i = 0; i < 6; ++i) order.push_back(idxGlobals + i);
            for (HudElementSlot s : kOsdElementOrder) order.push_back(idxElemBtns + s);
            for (ptrdiff_t i = 1; i < origOsdRows; ++i) order.push_back(i);
            for (ptrdiff_t i = 0; i < 6; ++i) order.push_back(idxMotionSub + i);
            order.push_back(idxElemBack);
            for (ptrdiff_t i = 0; i < kSharedElemCtrlCount; ++i) order.push_back(idxElemShared + i);
            applyTabWidgetOrder(osdTab, order, total);
        }

        LogInfo("[Menu] Injected HUD Motion, global HUD Layout controls & %d per-element submenus into OSD tab (origOsdRows=%td).",
                HUD_ELEM_COUNT, origOsdRows);
    }
}

void Hook_InfoPanelCopy(void* dstCapture, const void* srcCapture) {
    auto fnOrigCopy = reinterpret_cast<FnCopyQword>(g_exeBase + kRvaCopyQwordFn);
    fnOrigCopy(dstCapture, srcCapture);

    auto* cfg = reinterpret_cast<SmartScreenConfig*>(
        reinterpret_cast<uintptr_t>(dstCapture) - (offsetof(SmartScreenConfig, infoPanelFn) + 8)
    );
    void* screen = srcCapture ? *reinterpret_cast<void* const*>(srcCapture) : nullptr;
    InjectGameplayFovSubmenuIntoConfig(cfg, screen);
}

void DispatchNavBackAnim(void* screen) {
    if (!screen || g_exeBase == 0) return;
    auto fnGetRoot = reinterpret_cast<FnGetRootElement>(g_exeBase + kRvaGetRootElement);
    void* rootElem = nullptr;
    fnGetRoot(screen, &rootElem);
    if (!rootElem) return;

    AnimDispatchCtx ctx{};
    ctx.callback.vtable = reinterpret_cast<CmuiFuncVtable*>(g_exeBase + kRvaSrEmptyCmuiFuncVTable);
    ctx.delay = 0.0f;
    ctx.param1 = 1;
    ctx.flags = 0;
    ctx.param2 = 2;

    using FnDispatchAnim = void(*)(void* animComp, const char* eventName, AnimDispatchCtx* ctx);
    reinterpret_cast<FnDispatchAnim>(g_exeBase + kRvaUiDispatchAnimEvent)(
        reinterpret_cast<uint8_t*>(rootElem) + 0x70, "play_nav_back", &ctx);
}

bool HasAnyGameplayDialogOpen(void* screen) {
    if (!screen) return false;
    uintptr_t base = reinterpret_cast<uintptr_t>(screen);
    void* d0 = nullptr;
    void* d1 = nullptr;
    void* d2 = nullptr;
    void* d3 = nullptr;
    void* d4 = nullptr;
    SafeReadPtr(base + kOffScreenDialog0, &d0);
    SafeReadPtr(base + kOffScreenDialog1, &d1);
    SafeReadPtr(base + kOffScreenDialog2, &d2);
    SafeReadPtr(base + kOffScreenDialog3, &d3);
    SafeReadPtr(base + kOffScreenDialog4, &d4);
    return (d0 != nullptr) || (d1 != nullptr) || (d2 != nullptr) || (d3 != nullptr) || (d4 != nullptr);
}

void SaveAllModGameplaySettings() {
    SaveAllCameraFovsToIni();
    SaveAllHudMotionToIni();
    SaveHudCurveToIni();
    SaveHudLayoutToIni();
    SavePauseWhileUnfocusedToIni(GetSettings().pauseWhileUnfocused);
    SaveAutosaveSettingsToIni(GetSettings().autosaveSettings);
    SaveCollisionFixPresetToIni(GetSettings().collisionFix.preset);
    SnapshotSavedFovs();
    SyncSlidersFromSettings();
}

void* g_gameplayVtClone[kGameplayVtableSlots] = {};
bool  g_gameplayVtReady = false;

void* Hook_GameplayDtor(void* screen, uint32_t flags) {
    if (screen && g_exeBase != 0) {
        SafeWritePtr(reinterpret_cast<uintptr_t>(screen),
                     reinterpret_cast<void*>(g_exeBase + kRvaGameplayPrimaryVTable));
    }
    using FnDtor = void*(*)(void*, uint32_t);
    return reinterpret_cast<FnDtor>(g_exeBase + kRvaGameplayOrigDtor)(screen, flags);
}

int32_t Hook_GameplayCanSwitchTab(void* screen) {
    using FnCanSwitch = int32_t(*)(void*);
    auto fnOrig = reinterpret_cast<FnCanSwitch>(g_exeBase + kRvaGameplayOrigCanSwitchTab);
    if (!screen || !GetSettings().autosaveSettings || HasAnyGameplayDialogOpen(screen)) {
        return fnOrig(screen);
    }

    const uintptr_t base = reinterpret_cast<uintptr_t>(screen);
    int32_t openCount = 0;
    if (SafeReadI32(base + kOffScreenOpenCount, &openCount) && openCount > 0) {
        return fnOrig(screen);
    }

    if (HasCustomUnsavedChanges()) {
        SaveAllModGameplaySettings();
        RefreshApplyButtonVisibility(screen);
    }

    if (!HasVanillaUnsavedChanges(screen)) {
        return fnOrig(screen);
    }

    uint32_t flags = 0;
    SafeReadU32(base + kOffScreenFlags, &flags);
    if ((flags & 4u) != 0) {
        return 2;
    }

    const bool hasDiffChanged =
        reinterpret_cast<FnHasVanillaChanges>(g_exeBase + kRvaGameplayHasDiffChanges)(screen) != 0;
    uint8_t df2 = 0;
    uint8_t df4 = 0;
    SafeReadU8(base + kOffScreenFlagDf2, &df2);
    SafeReadU8(base + kOffScreenFlagDf4, &df4);

    if (hasDiffChanged && df2 == 0 && df4 == 0) {
        using FnShowDialog = void(*)(void*, void*, int32_t);
        reinterpret_cast<FnShowDialog>(g_exeBase + kRvaGameplayShowDialog)(
            screen, reinterpret_cast<uint8_t*>(screen) + kOffScreenTabDiffDialogSlot, 10);
        return 2;
    }

    SafeWriteU32(base + kOffScreenFlags, flags | 4u);
    LogInfo("[Menu] Autosaved Options -> Gameplay settings on tab switch.");
    return 2;
}

void InstallGameplayVtableHook(void* screen) {
    if (!screen || g_exeBase == 0) return;
    void* curVt = nullptr;
    if (!SafeReadPtr(reinterpret_cast<uintptr_t>(screen), &curVt) || !curVt) return;
    if (curVt == g_gameplayVtClone) return;
    void* expectedVt = reinterpret_cast<void*>(g_exeBase + kRvaGameplayPrimaryVTable);
    if (curVt != expectedVt) {
        LogWarn("[Menu] Unexpected OptionsGameplayScreen vtable %p (expected %p); tab autosave not hooked.",
                curVt, expectedVt);
        return;
    }

    if (!g_gameplayVtReady) {
        if (!SafeCloneVtable(curVt, g_gameplayVtClone, kGameplayVtableSlots)) return;
        g_gameplayVtClone[kVtableSlotScreenDtor]      = reinterpret_cast<void*>(&Hook_GameplayDtor);
        g_gameplayVtClone[kVtableSlotScreenCanSwitch] = reinterpret_cast<void*>(&Hook_GameplayCanSwitchTab);
        g_gameplayVtReady = true;
    }
    SafeWritePtr(reinterpret_cast<uintptr_t>(screen), g_gameplayVtClone);
}

void Hook_OnBack(void* capture) {
    if (HandleOptionsComboBackPressed(g_ui.currentScreen)) {
        return;
    }
    if (g_ui.inFovSubmenu) {
        SetFovSubmenuOpen(false);
        return;
    }
    if (g_ui.inHudMotionSubmenu) {
        SetHudMotionSubmenuOpen(false);
        return;
    }
    if (g_ui.activeHudElemSubmenu >= 0) {
        SetHudElemSubmenuOpen(-1);
        return;
    }
    HideHudLayoutPreview();
    g_ui.previewCurrentlyShown = false;
    void* screen = capture ? *reinterpret_cast<void* const*>(capture) : g_ui.currentScreen;
    auto fnOrigBack = reinterpret_cast<FnVoidCapture>(g_exeBase + kRvaOrigOnBack);

    if (GetSettings().autosaveSettings && screen) {
        if (HasAnyGameplayDialogOpen(screen)) {
            fnOrigBack(capture);
            return;
        }
        SaveAllModGameplaySettings();

        if (!HasVanillaUnsavedChanges(screen)) {
            fnOrigBack(capture);
            return;
        }

        const bool hasDiffChanged =
            reinterpret_cast<FnHasVanillaChanges>(g_exeBase + kRvaGameplayHasDiffChanges)(screen) != 0;
        uint8_t df2 = 0;
        uint8_t df4 = 0;
        SafeReadU8(reinterpret_cast<uintptr_t>(screen) + kOffScreenFlagDf2, &df2);
        SafeReadU8(reinterpret_cast<uintptr_t>(screen) + kOffScreenFlagDf4, &df4);

        if (hasDiffChanged && df2 == 0 && df4 == 0) {
            reinterpret_cast<FnVoidCapture>(g_exeBase + kRvaOrigOnApply)(capture);
            return;
        }

        const uintptr_t base = reinterpret_cast<uintptr_t>(screen);
        uint32_t flags = 0;
        if (SafeReadU32(base + kOffScreenFlags, &flags)) {
            SafeWriteU32(base + kOffScreenFlags, flags | 4u);
        }
        SafeWriteI32(base + kOffScreenResult, 0);

        void* rootTarget = screen;
        SafeReadPtr(base + kOffScreenRootHolder, &rootTarget);
        if (!rootTarget) rootTarget = screen;
        auto fnGetRoot = reinterpret_cast<FnGetRootElement>(g_exeBase + kRvaGetRootElement);
        void* rootElem = nullptr;
        fnGetRoot(rootTarget, &rootElem);
        if (rootElem) {
            reinterpret_cast<FnUiSetBool>(g_exeBase + kRvaUiSetEnabled)(rootElem, 0);
        }
        DispatchNavBackAnim(screen);
        LogInfo("[Menu] Autosaved Options -> Gameplay settings on Back.");
        return;
    }

    if (!HasVanillaUnsavedChanges(screen)) {
        RevertUnsavedHudMotionChanges();
        RevertUnsavedHudLayoutChanges();
        GetSettings().pauseWhileUnfocused = g_ui.savedPauseWhileUnfocused;
        NotifyPauseWhileUnfocusedChanged(GetSettings().pauseWhileUnfocused);
        GetSettings().autosaveSettings = g_ui.savedAutosaveSettings;
        GetSettings().collisionFix.preset = g_ui.savedCollisionFixPreset;
    }
    fnOrigBack(capture);
}

void Hook_OnApply(void* capture) {
    CloseOptionsComboDropdown(g_ui.currentScreen);
    SaveAllModGameplaySettings();
    LogInfo("[Menu] Applied and saved Camera FOV, HUD Motion & HUD Layout settings to INI.");
    auto fnOrigApply = reinterpret_cast<FnVoidCapture>(g_exeBase + kRvaOrigOnApply);
    fnOrigApply(capture);
    void* screen = capture ? *reinterpret_cast<void* const*>(capture) : g_ui.currentScreen;
    RefreshApplyButtonVisibility(screen);
}

void Hook_OnRestoreDefaults(void* capture) {
    CloseOptionsComboDropdown(g_ui.currentScreen);
    RestoreAllCamerasToVanilla();
    RestoreAllHudMotionToDefaults();
    GetSettings().hudCurveMode = HUD_CURVE_OFF;
    GetSettings().hudCurveStrengthPct = kHudCurveStrengthDefault;
    SyncHudCurveAtomicsFromSettings();
    SaveHudCurveToIni();
    GetSettings().hudLayout.ResetToDefaults();
    NotifyHudLayoutChanged(-1, HUD_EDIT_AXIS_BOTH);
    SaveHudLayoutToIni();
    GetSettings().pauseWhileUnfocused = true;
    NotifyPauseWhileUnfocusedChanged(true);
    SavePauseWhileUnfocusedToIni(true);
    GetSettings().autosaveSettings = false;
    SaveAutosaveSettingsToIni(false);
    GetSettings().collisionFix.preset = COLLISION_FIX_VANILLA;
    SaveCollisionFixPresetToIni(COLLISION_FIX_VANILLA);
    SnapshotSavedFovs();
    SyncSlidersFromSettings();
    auto fnOrigRestore = reinterpret_cast<FnVoidCapture>(g_exeBase + kRvaOrigOnRestoreDefaults);
    fnOrigRestore(capture);
    void* screen = capture ? *reinterpret_cast<void* const*>(capture) : g_ui.currentScreen;
    RefreshApplyButtonVisibility(screen);
}

void InstallSrdataVtableHook(uintptr_t vtableRva, uintptr_t guardRva,
                             void* invokeFn, void* copyFn, void* moveFn, void* destroyFn) {
    auto* vt = reinterpret_cast<CmuiFuncVtable*>(g_exeBase + vtableRva);
    vt->invoke = invokeFn;
    vt->copy = copyFn;
    vt->move = moveFn;
    vt->destroy = destroyFn;

    // Mark MSVC thread-safe local static guard as already initialized (INT32_MIN + 1 <= _Init_thread_epoch)
    auto* guard = reinterpret_cast<volatile int32_t*>(g_exeBase + guardRva);
    *guard = static_cast<int32_t>(0x80000001u);
}

void InstallSmartWrapVtableHook(uintptr_t vtableRva, uintptr_t guardRva, void* invokeFn) {
    // SmartScreen's boundary wrap vtables store [0]=invoke, [1]=0, [2]=copy, [3]=destroy (no move slot)
    auto* vt = reinterpret_cast<uint64_t*>(g_exeBase + vtableRva);
    vt[0] = reinterpret_cast<uint64_t>(invokeFn);
    vt[1] = 0;
    vt[2] = g_exeBase + kRvaOrigSmartWrapCopy;
    vt[3] = g_exeBase + kRvaOrigSmartWrapDestroy;

    auto* guard = reinterpret_cast<volatile int32_t*>(g_exeBase + guardRva);
    *guard = static_cast<int32_t>(0x80000001u);
}

} // namespace

bool InstallGameplayFovMenuHooks(uintptr_t exeBase) {
    if (exeBase == 0) return false;
    g_exeBase = exeBase;

    void* origNoop = reinterpret_cast<void*>(exeBase + kRvaNoopFn);
    void* origCopyQword = reinterpret_cast<void*>(exeBase + kRvaCopyQwordFn);

    // Initialize our static DLL-hosted CmuiFunc vtables
    InitHudLayoutPreview(exeBase);
    g_fovFormatterVtable = {
        reinterpret_cast<void*>(exeBase + kRvaOrigFovFormatterInvoke),
        origNoop,
        origNoop,
        origNoop
    };
    g_hudPosFormatterVtable = {
        reinterpret_cast<void*>(&Hook_HudPosFormatterInvoke),
        origNoop,
        origNoop,
        origNoop
    };
    g_hudScaleFormatterVtable = {
        reinterpret_cast<void*>(&Hook_HudScaleFormatterInvoke),
        origNoop,
        origNoop,
        origNoop
    };
    g_gameplayRowSpyVtable = {
        reinterpret_cast<void*>(&Hook_GameplayRowSpyInvoke),
        reinterpret_cast<void*>(&CopyCapture2),
        reinterpret_cast<void*>(&CopyCapture2),
        reinterpret_cast<void*>(&NoopDestroy)
    };
    g_pauseUnfocusedFactoryVtable = {
        reinterpret_cast<void*>(&Hook_PauseWhileUnfocusedFactoryInvoke),
        origCopyQword,
        origCopyQword,
        origNoop
    };
    g_autosaveSettingsFactoryVtable = {
        reinterpret_cast<void*>(&Hook_AutosaveSettingsFactoryInvoke),
        origCopyQword,
        origCopyQword,
        origNoop
    };
    g_collisionFixFactoryVtable = {
        reinterpret_cast<void*>(&Hook_CollisionFixFactoryInvoke),
        origCopyQword,
        origCopyQword,
        origNoop
    };
    g_fovSubmenuBtnFactoryVtable = {
        reinterpret_cast<void*>(&Hook_FovSubmenuBtnFactoryInvoke),
        origCopyQword,
        origCopyQword,
        origNoop
    };
    g_backBtnFactoryVtable = {
        reinterpret_cast<void*>(&Hook_BackBtnFactoryInvoke),
        origCopyQword,
        origCopyQword,
        origNoop
    };
    g_camSliderFactoryVtable = {
        reinterpret_cast<void*>(&Hook_CameraSliderFactoryInvoke),
        reinterpret_cast<void*>(&CopyCapture2),
        reinterpret_cast<void*>(&CopyCapture2),
        reinterpret_cast<void*>(&NoopDestroy)
    };
    g_openSubmenuClickVtable = {
        reinterpret_cast<void*>(&Hook_OpenSubmenuClick),
        origCopyQword,
        origCopyQword,
        origNoop
    };
    g_closeSubmenuClickVtable = {
        reinterpret_cast<void*>(&Hook_CloseSubmenuClick),
        origCopyQword,
        origCopyQword,
        origNoop
    };
    g_camSliderChangedVtable = {
        reinterpret_cast<void*>(&Hook_OnCameraSliderChanged),
        origCopyQword,
        origCopyQword,
        origNoop
    };
    g_osdRowSpyVtable = {
        reinterpret_cast<void*>(&Hook_OsdRowSpyInvoke),
        reinterpret_cast<void*>(&Hook_OsdRowSpyCopy),
        reinterpret_cast<void*>(&Hook_OsdRowSpyMove),
        reinterpret_cast<void*>(&Hook_OsdRowSpyDestroy)
    };
    g_osdMovedToggleSpyVtable = {
        reinterpret_cast<void*>(&Hook_OsdMovedToggleSpyInvoke),
        reinterpret_cast<void*>(&Hook_OsdMovedToggleSpyCopy),
        reinterpret_cast<void*>(&Hook_OsdMovedToggleSpyMove),
        reinterpret_cast<void*>(&Hook_OsdRowSpyDestroy)
    };
    g_hudMotionBtnFactoryVtable = {
        reinterpret_cast<void*>(&Hook_HudMotionBtnFactoryInvoke),
        origCopyQword,
        origCopyQword,
        origNoop
    };
    g_hudMotionBackBtnFactoryVtable = {
        reinterpret_cast<void*>(&Hook_HudMotionBackBtnFactoryInvoke),
        origCopyQword,
        origCopyQword,
        origNoop
    };
    g_hudMotionSliderFactoryVtable = {
        reinterpret_cast<void*>(&Hook_HudMotionSliderFactoryInvoke),
        reinterpret_cast<void*>(&CopyCapture2),
        reinterpret_cast<void*>(&CopyCapture2),
        reinterpret_cast<void*>(&NoopDestroy)
    };
    g_openHudMotionClickVtable = {
        reinterpret_cast<void*>(&Hook_OpenHudMotionClick),
        origCopyQword,
        origCopyQword,
        origNoop
    };
    g_closeHudMotionClickVtable = {
        reinterpret_cast<void*>(&Hook_CloseHudMotionClick),
        origCopyQword,
        origCopyQword,
        origNoop
    };
    g_hudMotionSliderChangedVtable = {
        reinterpret_cast<void*>(&Hook_OnHudMotionSliderChanged),
        origCopyQword,
        origCopyQword,
        origNoop
    };
    g_hudMotionRollChangedVtable = {
        reinterpret_cast<void*>(&Hook_OnHudMotionRollChanged),
        origCopyQword,
        origCopyQword,
        origNoop
    };
    g_hudMotionRollPostCreateVtable = {
        reinterpret_cast<void*>(&Hook_HudMotionRollPostCreate),
        origCopyQword,
        origCopyQword,
        origNoop
    };
    g_hudMotionRollSpyVtable = {
        reinterpret_cast<void*>(&Hook_HudMotionRollSpyInvoke),
        reinterpret_cast<void*>(&Hook_OsdRowSpyCopy),
        reinterpret_cast<void*>(&Hook_OsdRowSpyMove),
        reinterpret_cast<void*>(&Hook_OsdRowSpyDestroy)
    };
    g_hudElemBtnFactoryVtable = {
        reinterpret_cast<void*>(&Hook_HudElemBtnFactoryInvoke),
        reinterpret_cast<void*>(&CopyCapture2),
        reinterpret_cast<void*>(&CopyCapture2),
        reinterpret_cast<void*>(&NoopDestroy)
    };
    g_hudLayoutBackBtnFactoryVtable = {
        reinterpret_cast<void*>(&Hook_HudLayoutBackBtnFactoryInvoke),
        origCopyQword,
        origCopyQword,
        origNoop
    };
    g_hudLayoutResetBtnFactoryVtable = {
        reinterpret_cast<void*>(&Hook_HudLayoutResetBtnFactoryInvoke),
        origCopyQword,
        origCopyQword,
        origNoop
    };
    g_hudLayoutComboFactoryVtable = {
        reinterpret_cast<void*>(&Hook_HudLayoutComboFactoryInvoke),
        reinterpret_cast<void*>(&CopyCapture2),
        reinterpret_cast<void*>(&CopyCapture2),
        reinterpret_cast<void*>(&NoopDestroy)
    };
    g_hudLayoutSliderFactoryVtable = {
        reinterpret_cast<void*>(&Hook_HudLayoutSliderFactoryInvoke),
        reinterpret_cast<void*>(&CopyCapture2),
        reinterpret_cast<void*>(&CopyCapture2),
        reinterpret_cast<void*>(&NoopDestroy)
    };
    g_openHudElemClickVtable = {
        reinterpret_cast<void*>(&Hook_OpenHudElemClick),
        reinterpret_cast<void*>(&CopyCapture2),
        reinterpret_cast<void*>(&CopyCapture2),
        reinterpret_cast<void*>(&NoopDestroy)
    };
    g_closeHudElemClickVtable = {
        reinterpret_cast<void*>(&Hook_CloseHudElemClick),
        origCopyQword,
        origCopyQword,
        origNoop
    };
    g_resetHudLayoutElemClickVtable = {
        reinterpret_cast<void*>(&Hook_ResetHudLayoutElemClick),
        origCopyQword,
        origCopyQword,
        origNoop
    };
    g_hudLayoutComboChangedVtable = {
        reinterpret_cast<void*>(&Hook_OnHudLayoutComboChanged),
        origCopyQword,
        origCopyQword,
        origNoop
    };
    g_hudLayoutSliderChangedVtable = {
        reinterpret_cast<void*>(&Hook_OnHudLayoutSliderChanged),
        origCopyQword,
        origCopyQword,
        origNoop
    };
    g_customHoverInfoVtable = {
        reinterpret_cast<void*>(&Hook_CustomHoverInfo),
        reinterpret_cast<void*>(&CopyCapture5),
        reinterpret_cast<void*>(&CopyCapture5),
        reinterpret_cast<void*>(&NoopDestroy)
    };
    g_customNavWrapVtable = {
        reinterpret_cast<void*>(&Hook_CustomNavWrap),
        reinterpret_cast<void*>(&CopyCapture2),
        reinterpret_cast<void*>(&CopyCapture2),
        reinterpret_cast<void*>(&NoopDestroy)
    };

    // Patch writable .srdata CmuiFunc vtables (zero .text code modification!)
    InstallSrdataVtableHook(
        kRvaSrInfoPanelVTable,
        kRvaSrInfoPanelGuard,
        reinterpret_cast<void*>(exeBase + kRvaOrigInfoPanelInvoke),
        reinterpret_cast<void*>(&Hook_InfoPanelCopy),
        origCopyQword,
        origNoop
    );
    InstallSrdataVtableHook(
        kRvaSrOnBackVTable,
        kRvaSrOnBackGuard,
        reinterpret_cast<void*>(&Hook_OnBack),
        origCopyQword,
        origCopyQword,
        origNoop
    );
    InstallSrdataVtableHook(
        kRvaSrOnApplyVTable,
        kRvaSrOnApplyGuard,
        reinterpret_cast<void*>(&Hook_OnApply),
        origCopyQword,
        origCopyQword,
        origNoop
    );
    InstallSrdataVtableHook(
        kRvaSrOnRestoreVTable,
        kRvaSrOnRestoreGuard,
        reinterpret_cast<void*>(&Hook_OnRestoreDefaults),
        origCopyQword,
        origCopyQword,
        origNoop
    );
    InstallSmartWrapVtableHook(
        kRvaSrSmartUpWrapVTable,
        kRvaSrSmartUpWrapGuard,
        reinterpret_cast<void*>(&Hook_SmartUpWrap)
    );
    InstallSmartWrapVtableHook(
        kRvaSrSmartDownWrapVTable,
        kRvaSrSmartDownWrapGuard,
        reinterpret_cast<void*>(&Hook_SmartDownWrap)
    );

    LogInfo("[Menu] Installed Denuvo-safe .srdata hooks for Options -> Gameplay (FOV, HUD Motion & HUD Layout).");
    return true;
}

void OnGameplayOptionsTick(void* screen) {
    if (!screen || screen != g_ui.currentScreen) {
        return;
    }

    if (!ShouldShowHudLayoutPreview(screen)) {
        if (g_ui.previewCurrentlyShown) {
            HideHudLayoutPreview();
            g_ui.previewCurrentlyShown = false;
        }
        return;
    }

    const float aspect = GetHudViewportAspectRatio();
    const bool needsMeasuredSync = g_ui.previewCurrentlyShown && HudLayoutPreviewNeedsMeasuredSync();
    if (!g_ui.previewCurrentlyShown || std::fabs(aspect - g_ui.lastPreviewAspect) > 0.005f || needsMeasuredSync) {
        g_ui.previewCurrentlyShown = true;
        g_ui.lastPreviewAspect = aspect;
        if (g_ui.activeHudElemSubmenu >= 0 && !needsMeasuredSync) {
            SyncHudLayoutControlsFromSettings(true);
        } else {
            UpdateHudLayoutPreview(screen, GetSettings().hudLayout,
                                   GetCurrentPreviewSlot(), -1, HUD_EDIT_AXIS_BOTH);
        }
    }
}

} // namespace glmod
