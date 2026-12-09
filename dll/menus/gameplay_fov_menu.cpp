#include "menus/gameplay_fov_menu.h"
#include "menus/options_combo_ui.h"
#include "camera/fov_controller.h"
#include "config/settings.h"
#include "core/logger.h"

#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <vector>

namespace glmod {
namespace {

// Verified RVAs in GridLegends.exe (base 0x140000000, size 438845000)
constexpr uintptr_t kRvaNoopFn                 = 0x0007D8B0;
constexpr uintptr_t kRvaCopyQwordFn            = 0x001D9970;
constexpr uintptr_t kRvaGetRootElement         = 0x00293B90;
constexpr uintptr_t kRvaSetWidgetText          = 0x0035C450;
constexpr uintptr_t kRvaConstructSlider        = 0x003F4BC0;
constexpr uintptr_t kRvaSetSliderValue         = 0x003F6980;
constexpr uintptr_t kRvaSetSliderCallback      = 0x003F69F0;
constexpr uintptr_t kRvaCreateButtonWidget     = 0x0040FA40;
constexpr uintptr_t kRvaOrigOnBack             = 0x004614D0;
constexpr uintptr_t kRvaOrigOnApply            = 0x00461650;
constexpr uintptr_t kRvaOrigInfoPanelInvoke    = 0x00461710;
constexpr uintptr_t kRvaOrigFovFormatterInvoke = 0x00461770;
constexpr uintptr_t kRvaOrigOnRestoreDefaults  = 0x004617C0;
constexpr uintptr_t kRvaBindHoverInfoPanel     = 0x00471590;
constexpr uintptr_t kRvaAddSmartScreenWidget   = 0x004DF6B0;
constexpr uintptr_t kRvaAttachWidget           = 0x008C9A90;
constexpr uintptr_t kRvaFindElementByPath      = 0x008CE9F0;
constexpr uintptr_t kRvaGetLocalizedString     = 0x008D0D90;
constexpr uintptr_t kRvaUiSetEnabled           = 0x008DF5A0;
constexpr uintptr_t kRvaSetChangedOptionVis    = 0x008E0400; // Control::SetChangedOptionVisible(control, uint8_t)
constexpr uintptr_t kRvaUiSetVisible           = 0x008E3090;
constexpr uintptr_t kRvaGetUiAllocator         = 0x008F8250;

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
using FnSetWidgetText       = void(*)(void* rootElem, void* labelObj, const char* text);
using FnCreateButtonWidget  = void*(*)(void* screen, void* panel, const char* elemPath, const char* label, CmuiFunc* onClick, uint8_t flag);
using FnBindHoverInfoPanel  = void(*)(void* screen, void* widget, const char* lngKey, uint8_t flag);
using FnAddSmartScreenWidget = void(*)(SmartScreenConfig* cfg, int tabIdx, uint32_t widgetType, CmuiFunc* factory);
using FnGetLocalizedString  = const char*(*)(void* screen, const char* lngKey);
using FnUiSetBool           = void(*)(void* uiElem, uint8_t val);
using FnGetUiAllocator      = void*(*)();

struct GameplayMenuState {
    void* currentScreen = nullptr;
    bool inFovSubmenu = false;
    bool suppressSliderCb = false;
    std::vector<void*> gameplayRows;
    std::vector<void*> fovSubmenuRows;
    void* cameraSliders[CAM_COUNT] = {};
    float savedFovDeg[CAM_COUNT] = {};

    void Reset(void* screen) {
        currentScreen = screen;
        inFovSubmenu = false;
        suppressSliderCb = false;
        gameplayRows.clear();
        fovSubmenuRows.clear();
        for (int i = 0; i < CAM_COUNT; ++i) {
            cameraSliders[i] = nullptr;
            savedFovDeg[i] = 0.0f;
        }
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

void CopyCapture2(void* dst, const void* src) {
    std::memcpy(dst, src, 16);
}

void NoopDestroy(void*) {}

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
}

void UpdateSliderChangedDot(int slot, float curDeg) {
    if (slot < 0 || slot >= CAM_COUNT || !g_ui.cameraSliders[slot] || g_exeBase == 0) return;
    bool changed = std::fabs(curDeg - g_ui.savedFovDeg[slot]) >= 0.25f;
    reinterpret_cast<FnUiSetBool>(g_exeBase + kRvaSetChangedOptionVis)(
        g_ui.cameraSliders[slot], changed ? 1 : 0);
}

void SyncSlidersFromSettings() {
    auto fnSetVal = reinterpret_cast<FnSetSliderValue>(g_exeBase + kRvaSetSliderValue);
    const auto& cfg = GetSettings();
    g_ui.suppressSliderCb = true;
    for (int i = 0; i < CAM_COUNT; ++i) {
        if (g_ui.cameraSliders[i] != nullptr) {
            float deg = (cfg.cameraFovDeg[i] > 0.0f) ? cfg.cameraFovDeg[i] : kCameraSlots[i].sliderDefaultDeg;
            fnSetVal(g_ui.cameraSliders[i], deg / 100.0f);
            UpdateSliderChangedDot(i, deg);
        }
    }
    g_ui.suppressSliderCb = false;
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
}

void Hook_OpenSubmenuClick(void* /*capture*/) {
    SetFovSubmenuOpen(true);
}

void Hook_CloseSubmenuClick(void* /*capture*/) {
    SetFovSubmenuOpen(false);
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
    return widget;
}

void* CreateNativeButtonRow(void* screen, void* panel, const char* elemPath,
                            const char* label, CmuiFuncVtable* clickVtable) {
    auto fnCreateBtn = reinterpret_cast<FnCreateButtonWidget>(g_exeBase + kRvaCreateButtonWidget);
    auto fnBindInfo = reinterpret_cast<FnBindHoverInfoPanel>(g_exeBase + kRvaBindHoverInfoPanel);

    CmuiFunc onClick{};
    onClick.vtable = clickVtable;
    onClick.capture[0] = reinterpret_cast<uint64_t>(screen);

    void* btn = fnCreateBtn(screen, panel, elemPath, label, &onClick, 0);
    if (btn) {
        fnBindInfo(screen, btn, "lng_options_gameplay_fov_info", 0);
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
    return CreateNativeButtonRow(screen, panel, elemPath, "Field of View", &g_openSubmenuClickVtable);
}

void* Hook_BackBtnFactoryInvoke(void* capture, void** pPanel, const char** pElemPath, void** pRowElem) {
    void* screen = reinterpret_cast<void*>(reinterpret_cast<uint64_t*>(capture)[0]);
    void* panel = pPanel ? *pPanel : nullptr;
    const char* elemPath = pElemPath ? *pElemPath : "";
    void* btn = CreateNativeButtonRow(screen, panel, elemPath, "< Back (Gameplay)", &g_closeSubmenuClickVtable);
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
    auto fnBindInfo = reinterpret_cast<FnBindHoverInfoPanel>(g_exeBase + kRvaBindHoverInfoPanel);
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

    // 6. Bind hover info panel text
    fnBindInfo(screen, slider, "lng_options_gameplay_fov_info", 0);

    // 7. Set initial slider value without triggering a write-back, and sync changed_option dot
    const auto& cfg = GetSettings();
    float initDeg = (cfg.cameraFovDeg[slot] > 0.0f) ? cfg.cameraFovDeg[slot] : kCameraSlots[slot].sliderDefaultDeg;
    g_ui.suppressSliderCb = true;
    fnSetSliderVal(slider, initDeg / 100.0f);
    g_ui.suppressSliderCb = false;
    UpdateSliderChangedDot(slot, initDeg);

    // 8. Start hidden until user opens "Field of View"
    if (pRowElem && *pRowElem) {
        g_ui.fovSubmenuRows.push_back(*pRowElem);
        SetRowVisibleAndEnabled(*pRowElem, false);
    }

    LogInfo("[Menu] Created native FOV slider [%d] \"%s\" (init=%.0f deg)", slot, label, initDeg);
    return slider;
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
    auto fnOrigBack = reinterpret_cast<FnVoidCapture>(g_exeBase + kRvaOrigOnBack);
    fnOrigBack(capture);
}

void Hook_OnApply(void* capture) {
    CloseOptionsComboDropdown(g_ui.currentScreen);
    SaveAllCameraFovsToIni();
    SnapshotSavedFovs();
    SyncSlidersFromSettings();
    auto fnOrigApply = reinterpret_cast<FnVoidCapture>(g_exeBase + kRvaOrigOnApply);
    fnOrigApply(capture);
}

void Hook_OnRestoreDefaults(void* capture) {
    CloseOptionsComboDropdown(g_ui.currentScreen);
    RestoreAllCamerasToVanilla();
    SyncSlidersFromSettings();
    auto fnOrigRestore = reinterpret_cast<FnVoidCapture>(g_exeBase + kRvaOrigOnRestoreDefaults);
    fnOrigRestore(capture);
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

    LogInfo("[Menu] Installed Denuvo-safe .srdata hooks for Options -> Gameplay -> Field of View.");
    return true;
}

} // namespace glmod
