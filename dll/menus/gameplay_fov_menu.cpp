#include "menus/gameplay_fov_menu.h"
#include "menus/options_combo_ui.h"
#include "camera/fov_controller.h"
#include "config/settings.h"
#include "core/logger.h"
#include "hud/hud_motion.h"

#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

namespace glmod {
namespace {

// Verified RVAs in GridLegends.exe (base 0x140000000, size 438845000)
constexpr uintptr_t kRvaNoopFn                 = 0x0007D8B0;
constexpr uintptr_t kRvaCopyQwordFn            = 0x001D9970;
constexpr uintptr_t kRvaSetHoverCallback       = 0x002949A0;
constexpr uintptr_t kRvaGetRootElement         = 0x00293B90;
constexpr uintptr_t kRvaSetWidgetText          = 0x0035C450;
constexpr uintptr_t kRvaSetToggleValue         = 0x00361AA0;
constexpr uintptr_t kRvaConstructSlider        = 0x003F4BC0;
constexpr uintptr_t kRvaSetSliderValue         = 0x003F6980;
constexpr uintptr_t kRvaSetSliderCallback      = 0x003F69F0;
constexpr uintptr_t kRvaCreateButtonWidget     = 0x0040FA40;
constexpr uintptr_t kRvaMenuHoverAnim          = 0x00424240; // plays 'play_hover_on' on screen root (focusState == 0)
constexpr uintptr_t kRvaOrigOnBack             = 0x004614D0;
constexpr uintptr_t kRvaOrigOnApply            = 0x00461650;
constexpr uintptr_t kRvaOrigInfoPanelInvoke    = 0x00461710;
constexpr uintptr_t kRvaOrigFovFormatterInvoke = 0x00461770;
constexpr uintptr_t kRvaOrigOnRestoreDefaults  = 0x004617C0;
constexpr uintptr_t kRvaHasVanillaChanges      = 0x00472180; // OptionsGameplayScreen::HasUnsavedChanges(screen)
constexpr uintptr_t kRvaOrigSmartWrapDestroy   = 0x004DE7E0;
constexpr uintptr_t kRvaOrigSmartUpWrapInvoke  = 0x004DE820;
constexpr uintptr_t kRvaOrigSmartDownWrapInvoke = 0x004DE830;
constexpr uintptr_t kRvaOrigSmartWrapCopy      = 0x004DE840;
constexpr uintptr_t kRvaAddSmartScreenWidget   = 0x004DF6B0;
constexpr uintptr_t kRvaAddSmartScreenBoolToggle = 0x004DF800;
constexpr uintptr_t kRvaAttachWidget           = 0x008C9A90;
constexpr uintptr_t kRvaFindElementByPath      = 0x008CE9F0;
constexpr uintptr_t kRvaFocusWidget            = 0x008CF110; // FocusManager::SetFocus(focusTarget)
constexpr uintptr_t kRvaGetLocalizedString     = 0x008D0D90;
constexpr uintptr_t kRvaFocusNodeSetOnNavigate = 0x008DECC0; // FocusNode::SetOnNavigate(focusNode, CmuiFunc*)
constexpr uintptr_t kRvaSetPromptVisible       = 0x008DEDF0; // Control::SetVisibleAndEnabled(promptCtrl, uint8_t)
constexpr uintptr_t kRvaUiSetEnabled           = 0x008DF5A0;
constexpr uintptr_t kRvaSetChangedOptionVis    = 0x008E0400; // Control::SetChangedOptionVisible(control, uint8_t)
constexpr uintptr_t kRvaScrollbarSetValue      = 0x008E0B50; // Scrollbar::SetValue(sb, float norm, uint8_t notify)
constexpr uintptr_t kRvaUiSetVisible           = 0x008E3090;
constexpr uintptr_t kRvaGetUiAllocator         = 0x008F8250;

// OptionsGameplayScreen member offsets
constexpr uintptr_t kOffScreenTabMgr           = 0x268;      // +0x2D0 inside = activeTabIdx
constexpr uintptr_t kOffScreenScrollbars       = 0x270;      // Scrollbar** indexed by activeTabIdx
constexpr uintptr_t kOffTabMgrActiveTab        = 0x2D0;
constexpr uintptr_t kOffScreenApplyPrompt      = 0x1140;     // Vanilla bottom-bar "Apply" prompt widget

// SliderExtendedControl child sub-control offsets (each is a BaseControl/TrackBar with vtable[18] == kRvaSetHoverCallback)
constexpr uintptr_t kOffSliderPrevArrow        = 0x188;
constexpr uintptr_t kOffSliderNextArrow        = 0x190;
constexpr uintptr_t kOffSliderTrack            = 0x198;
constexpr size_t    kVtableSlotGetFocusNode    = 3;          // +0x18
constexpr size_t    kVtableSlotSetHoverCb      = 18;         // +0x90

// Writable .srdata CmuiFunc vtable & MSVC thread-safe static init guard RVAs
constexpr uintptr_t kRvaSrOnApplyVTable        = 0x01A76358;
constexpr uintptr_t kRvaSrOnApplyGuard         = 0x01A76378;
constexpr uintptr_t kRvaSrOnBackVTable         = 0x01A76380;
constexpr uintptr_t kRvaSrOnBackGuard          = 0x01A763A0;
constexpr uintptr_t kRvaSrOnRestoreVTable      = 0x01A763A8;
constexpr uintptr_t kRvaSrOnRestoreGuard       = 0x01A763C8;
constexpr uintptr_t kRvaSrInfoPanelVTable      = 0x01A763D0;
constexpr uintptr_t kRvaSrInfoPanelGuard       = 0x01A763F0;
constexpr uintptr_t kRvaSrVanillaFovVTable     = 0x01A76470;
constexpr uintptr_t kRvaSrSmartUpWrapVTable    = 0x01A79EF8;
constexpr uintptr_t kRvaSrSmartUpWrapGuard     = 0x01A79F18;
constexpr uintptr_t kRvaSrSmartDownWrapVTable  = 0x01A79F20;
constexpr uintptr_t kRvaSrSmartDownWrapGuard   = 0x01A79F40;

constexpr uint32_t kWidgetTypeButton = 1;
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
};

struct GameplayMenuState {
    void* currentScreen = nullptr;
    bool inFovSubmenu = false;
    bool inHudMotionSubmenu = false;
    bool suppressSliderCb = false;
    bool suppressToggleCb = false;
    void* activeCustomHoverCtrl = nullptr;
    void* lastHoverSoundGroup = nullptr;
    ULONGLONG lastHoverLeaveTick = 0;

    ptrdiff_t expectedGameplayCount = 0;
    ptrdiff_t invokedGameplayCount = 0;
    std::vector<void*> gameplayRows;
    std::vector<void*> gameplayWidgets;
    void* fovSubmenuBtn = nullptr;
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

    void Reset(void* screen) {
        currentScreen = screen;
        inFovSubmenu = false;
        inHudMotionSubmenu = false;
        suppressSliderCb = false;
        suppressToggleCb = false;
        activeCustomHoverCtrl = nullptr;
        lastHoverSoundGroup = nullptr;
        lastHoverLeaveTick = 0;

        expectedGameplayCount = 0;
        invokedGameplayCount = 0;
        gameplayRows.clear();
        gameplayWidgets.clear();
        fovSubmenuBtn = nullptr;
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
    }
};

uintptr_t g_exeBase = 0;
GameplayMenuState g_ui;

// Static CmuiFunc vtables living in our DLL (no heap lifetime issues)
CmuiFuncVtable g_fovFormatterVtable{};
CmuiFuncVtable g_gameplayRowSpyVtable{};
CmuiFuncVtable g_fovSubmenuBtnFactoryVtable{};
CmuiFuncVtable g_backBtnFactoryVtable{};
CmuiFuncVtable g_camSliderFactoryVtable{};
CmuiFuncVtable g_openSubmenuClickVtable{};
CmuiFuncVtable g_closeSubmenuClickVtable{};
CmuiFuncVtable g_camSliderChangedVtable{};

CmuiFuncVtable g_osdRowSpyVtable{};
CmuiFuncVtable g_hudMotionBtnFactoryVtable{};
CmuiFuncVtable g_hudMotionBackBtnFactoryVtable{};
CmuiFuncVtable g_hudMotionSliderFactoryVtable{};
CmuiFuncVtable g_openHudMotionClickVtable{};
CmuiFuncVtable g_closeHudMotionClickVtable{};
CmuiFuncVtable g_hudMotionSliderChangedVtable{};
CmuiFuncVtable g_hudMotionRollChangedVtable{};
CmuiFuncVtable g_hudMotionRollPostCreateVtable{};
CmuiFuncVtable g_hudMotionRollSpyVtable{};
CmuiFuncVtable g_customHoverInfoVtable{};
CmuiFuncVtable g_customNavWrapVtable{};

void CopyCapture2(void* dst, const void* src) {
    std::memcpy(dst, src, 16);
}

void CopyCapture4(void* dst, const void* src) {
    std::memcpy(dst, src, 32);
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
        if (dirY == 1 && !g_ui.inHudMotionSubmenu && !g_ui.osdWidgets.empty()) {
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
            void* osdTailWidget = g_ui.hudMotionRollToggle
                                      ? g_ui.hudMotionRollToggle
                                      : g_ui.hudMotionSliders[HUD_MOTION_COUNT - 1];
            if (origTarget == osdTailWidget) {
                if (!g_ui.inHudMotionSubmenu && !g_ui.osdWidgets.empty()) {
                    SafeFocusAndScrollWidget(screen, g_ui.osdWidgets.back(), 1.0f);
                    return 1;
                }
                if (g_ui.inHudMotionSubmenu && !g_ui.hudMotionSubmenuWidgets.empty()) {
                    SafeFocusAndScrollWidget(screen, g_ui.hudMotionSubmenuWidgets.back(), 1.0f);
                    return 1;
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

void Hook_CustomHoverInfo(void* capture, const uint32_t* focusStatePtr) {
    if (!capture || !focusStatePtr || g_exeBase == 0) return;
    auto* cap = reinterpret_cast<const uint64_t*>(capture);
    void* screen = reinterpret_cast<void*>(cap[0]);
    const char* text = reinterpret_cast<const char*>(cap[1]);
    void* ctrl = reinterpret_cast<void*>(cap[2]);
    void* group = cap[3] ? reinterpret_cast<void*>(cap[3]) : ctrl;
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

void BindCustomHoverInfo(void* screen, void* widget, const char* infoText, void* groupWidget = nullptr) {
    if (!screen || !widget || !infoText || !HasHoverCallbackSlot(widget)) return;
    CmuiFunc hoverCb{};
    hoverCb.vtable = &g_customHoverInfoVtable;
    hoverCb.capture[0] = reinterpret_cast<uint64_t>(screen);
    hoverCb.capture[1] = reinterpret_cast<uint64_t>(infoText);
    hoverCb.capture[2] = reinterpret_cast<uint64_t>(widget);
    hoverCb.capture[3] = reinterpret_cast<uint64_t>(groupWidget ? groupWidget : widget);
    auto** vt = *reinterpret_cast<void***>(widget);
    if (vt && vt[kVtableSlotSetHoverCb]) {
        reinterpret_cast<FnSetHoverCallback>(vt[kVtableSlotSetHoverCb])(widget, &hoverCb);
    }
}

void BindSliderChildrenCustomHoverInfo(void* screen, void* slider, const char* infoText) {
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
            BindCustomHoverInfo(screen, child, infoText, slider);
        }
    }
}

void SetRowVisibleAndEnabled(void* rowElem, bool show) {
    if (!rowElem) return;
    auto fnVis = reinterpret_cast<FnUiSetBool>(g_exeBase + kRvaUiSetVisible);
    auto fnEn = reinterpret_cast<FnUiSetBool>(g_exeBase + kRvaUiSetEnabled);
    fnVis(rowElem, show ? 1 : 0);
    fnEn(rowElem, show ? 1 : 0);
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
}

void RevertUnsavedHudMotionChanges() {
    auto& cfg = GetSettings();
    for (int i = 0; i < HUD_MOTION_COUNT; ++i) {
        cfg.hudMotion[i] = g_ui.savedHudMotion[i];
    }
    cfg.hudMotionRoll = g_ui.savedHudMotionRoll;
    SyncHudMotionAtomicsFromSettings();
}

bool SafeReadApplyPrompt(void* screen, void** outPrompt) {
    if (!screen || !outPrompt) return false;
    __try {
        *outPrompt = *reinterpret_cast<void* const*>(reinterpret_cast<uintptr_t>(screen) + kOffScreenApplyPrompt);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool HasVanillaUnsavedChanges(void* screen) {
    if (!screen || g_exeBase == 0) return false;
    return reinterpret_cast<FnHasVanillaChanges>(g_exeBase + kRvaHasVanillaChanges)(screen) != 0;
}

bool HasCustomUnsavedChanges() {
    const auto& cfg = GetSettings();
    if (cfg.hudMotionRoll != g_ui.savedHudMotionRoll) {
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
    if (!SafeReadApplyPrompt(screen, &applyPrompt) || !applyPrompt) return;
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
    if (open) {
        CloseOptionsComboDropdown(g_ui.currentScreen);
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
    g_ui.activeCustomHoverCtrl = nullptr;
    RefreshApplyButtonVisibility(g_ui.currentScreen);
    SafeFocusAndScrollWidget(g_ui.currentScreen, open ? g_ui.hudMotionBackBtn : g_ui.hudMotionBtn, 0.0f);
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
                                      const char* infoText) {
    auto fnCreateBtn = reinterpret_cast<FnCreateButtonWidget>(g_exeBase + kRvaCreateButtonWidget);

    CmuiFunc onClick{};
    onClick.vtable = clickVtable;
    onClick.capture[0] = reinterpret_cast<uint64_t>(screen);

    void* btn = fnCreateBtn(screen, panel, elemPath, label, &onClick, 0);
    if (btn && infoText) {
        BindCustomHoverInfo(screen, btn, infoText);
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
        screen, panel, elemPath, "Field of View", &g_openSubmenuClickVtable,
        "Configure individual Field of View angles for each driving camera.");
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
        screen, panel, elemPath, "< Back (Gameplay)", &g_closeSubmenuClickVtable,
        "Return to Gameplay options.");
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
    auto fnSetText = reinterpret_cast<FnSetWidgetText>(g_exeBase + kRvaSetWidgetText);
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
        label = kCameraSlots[slot].fallbackLabel;
    }
    uint64_t rootBuf[8] = {};
    void** rootSlot = fnGetRoot(slider, reinterpret_cast<void**>(rootBuf));
    void* labelObj = *reinterpret_cast<void**>(reinterpret_cast<uintptr_t>(slider) + 0x280);
    if (rootSlot && *rootSlot && labelObj) {
        fnSetText(*rootSlot, labelObj, label);
    }

    // 6. Bind camera-specific hover info panel text + hover audio across slider and children
    BindCustomHoverInfo(screen, slider, kCameraSlots[slot].infoText);
    BindSliderChildrenCustomHoverInfo(screen, slider, kCameraSlots[slot].infoText);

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
        screen, panel, elemPath, "HUD Motion", &g_openHudMotionClickVtable,
        "Configure HUD movement effects while driving");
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
        screen, panel, elemPath, "< Back (On-Screen Display)", &g_closeHudMotionClickVtable,
        "Return to On-Screen Display options.");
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
    auto fnSetText = reinterpret_cast<FnSetWidgetText>(g_exeBase + kRvaSetWidgetText);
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

    uint64_t rootBuf[8] = {};
    void** rootSlot = fnGetRoot(slider, reinterpret_cast<void**>(rootBuf));
    void* labelObj = *reinterpret_cast<void**>(reinterpret_cast<uintptr_t>(slider) + 0x280);
    if (rootSlot && *rootSlot && labelObj) {
        fnSetText(*rootSlot, labelObj, kHudMotionSlots[slot].label);
    }

    BindCustomHoverInfo(screen, slider, kHudMotionSlots[slot].infoText);
    BindSliderChildrenCustomHoverInfo(screen, slider, kHudMotionSlots[slot].infoText);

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
            slot, kHudMotionSlots[slot].label, initVal);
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
        BindCustomHoverInfo(g_ui.currentScreen, widget,
                            "Rotates the HUD smoothly in response to the camera's bank angle.");
    }
    if (pRowElem && *pRowElem) {
        g_ui.hudMotionSubmenuRows.push_back(*pRowElem);
        SetRowVisibleAndEnabled(*pRowElem, false);
    }
    return widget;
}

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

    TabEntry& gameplayTab = cfg->tabsBegin[0];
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
    g_ui.expectedGameplayCount = rowCount;
    SnapshotSavedFovs();
    ResetOptionsComboUiForScreen(screen);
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

    // 2. Append "< Back (Gameplay)" + 7 per-camera FOV sliders via engine's AddSmartScreenWidget
    auto fnAddWidget = reinterpret_cast<FnAddSmartScreenWidget>(g_exeBase + kRvaAddSmartScreenWidget);

    CmuiFunc backFn{};
    backFn.vtable = &g_backBtnFactoryVtable;
    backFn.capture[0] = reinterpret_cast<uint64_t>(screen);
    fnAddWidget(cfg, 0, kWidgetTypeButton, &backFn);

    for (int slot = 0; slot < CAM_COUNT; ++slot) {
        CmuiFunc sliderFn{};
        sliderFn.vtable = &g_camSliderFactoryVtable;
        sliderFn.capture[0] = reinterpret_cast<uint64_t>(screen);
        sliderFn.capture[1] = static_cast<uint64_t>(slot);
        fnAddWidget(cfg, 0, kWidgetTypeSlider, &sliderFn);
    }

    LogInfo("[Menu] Injected 1 sub-menu button + 1 back button + %d camera FOV sliders into Options -> Gameplay.", CAM_COUNT);

    // 3. Inject "HUD Motion" sub-menu (1 button at TOP + 1 back button + 4 sliders at tail) into Tab 2 (On-Screen Display)
    if (tabCount > kTabIdxOsd) {
        ptrdiff_t origOsdRows = 0;
        if (cfg->tabsBegin[kTabIdxOsd].begin && cfg->tabsBegin[kTabIdxOsd].end &&
            cfg->tabsBegin[kTabIdxOsd].end >= cfg->tabsBegin[kTabIdxOsd].begin) {
            origOsdRows = cfg->tabsBegin[kTabIdxOsd].end - cfg->tabsBegin[kTabIdxOsd].begin;
        }
        g_ui.expectedOsdCount = origOsdRows;

        // Append our new rows FIRST (so Tab 2 vector reallocation finishes before shifting/wrapping entries)
        CmuiFunc hudMotionBtnFn{};
        hudMotionBtnFn.vtable = &g_hudMotionBtnFactoryVtable;
        hudMotionBtnFn.capture[0] = reinterpret_cast<uint64_t>(screen);
        fnAddWidget(cfg, kTabIdxOsd, kWidgetTypeButton, &hudMotionBtnFn);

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

        // Append native "Rotation" boolean toggle right after the 4 HUD motion sliders
        {
            EngineUiString label{};
            constexpr const char kRotLabel[] = "Rotation";
            static_assert(sizeof(kRotLabel) <= sizeof(label.buf), "Label must fit inline SSO buffer (<16 chars)");
            std::memcpy(label.buf, kRotLabel, sizeof(kRotLabel));
            label.size = sizeof(kRotLabel) - 1;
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

        // Move "HUD Motion" button from index origOsdRows to index 0 (very top of OSD tab)
        // using proper CmuiFunc move/destroy semantics, then wrap the vanilla OSD rows [1..origOsdRows].
        TabEntry& osdTab = cfg->tabsBegin[kTabIdxOsd];
        ptrdiff_t vanillaStart = 0;
        if (origOsdRows > 0 && osdTab.begin && (osdTab.end - osdTab.begin) > origOsdRows) {
            WidgetEntry btnEntry = osdTab.begin[origOsdRows]; // hudMotionBtn uses CopyQword/Noop
            for (ptrdiff_t i = origOsdRows - 1; i >= 0; --i) {
                MoveWidgetEntry(osdTab.begin[i + 1], osdTab.begin[i]);
            }
            osdTab.begin[0] = btnEntry;
            vanillaStart = 1;
        }
        for (ptrdiff_t i = vanillaStart; i < vanillaStart + origOsdRows; ++i) {
            WidgetEntry& entry = osdTab.begin[i];
            if (entry.factory.vtable && entry.factory.vtable != &g_osdRowSpyVtable) {
                entry.factory.capture[7] = reinterpret_cast<uint64_t>(entry.factory.vtable);
                entry.factory.vtable = &g_osdRowSpyVtable;
            }
        }

        LogInfo("[Menu] Injected 'HUD Motion' at top + 1 back + %d sliders + 'Rotation' toggle into Options -> Gameplay -> OSD (origOsdRows=%td).",
                HUD_MOTION_COUNT, origOsdRows);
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
    void* screen = capture ? *reinterpret_cast<void* const*>(capture) : g_ui.currentScreen;
    if (!HasVanillaUnsavedChanges(screen)) {
        RevertUnsavedHudMotionChanges();
    }
    auto fnOrigBack = reinterpret_cast<FnVoidCapture>(g_exeBase + kRvaOrigOnBack);
    fnOrigBack(capture);
}

void Hook_OnApply(void* capture) {
    CloseOptionsComboDropdown(g_ui.currentScreen);
    SaveAllCameraFovsToIni();
    SaveAllHudMotionToIni();
    SnapshotSavedFovs();
    SyncSlidersFromSettings();
    LogInfo("[Menu] Applied and saved Camera FOV & HUD Motion settings to INI.");
    auto fnOrigApply = reinterpret_cast<FnVoidCapture>(g_exeBase + kRvaOrigOnApply);
    fnOrigApply(capture);
    void* screen = capture ? *reinterpret_cast<void* const*>(capture) : g_ui.currentScreen;
    RefreshApplyButtonVisibility(screen);
}

void Hook_OnRestoreDefaults(void* capture) {
    CloseOptionsComboDropdown(g_ui.currentScreen);
    RestoreAllCamerasToVanilla();
    RestoreAllHudMotionToDefaults();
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
    g_fovFormatterVtable = {
        reinterpret_cast<void*>(exeBase + kRvaOrigFovFormatterInvoke),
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
    g_customHoverInfoVtable = {
        reinterpret_cast<void*>(&Hook_CustomHoverInfo),
        reinterpret_cast<void*>(&CopyCapture4),
        reinterpret_cast<void*>(&CopyCapture4),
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

    LogInfo("[Menu] Installed Denuvo-safe .srdata hooks for Options -> Gameplay -> Field of View.");
    return true;
}

} // namespace glmod
