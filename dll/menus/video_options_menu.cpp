#include "menus/video_options_menu.h"
#include "menus/options_combo_ui.h"
#include "config/settings.h"
#include "core/logger.h"

#include <cstddef>
#include <cstdint>
#include <cstring>

namespace glmod {
namespace {

// Verified RVAs in GridLegends.exe (base 0x140000000, size 438845000)
constexpr uintptr_t kRvaNoopFn                     = 0x0007D8B0;
constexpr uintptr_t kRvaCopyQwordFn                = 0x001D9970;
constexpr uintptr_t kRvaSetToggleValue             = 0x00361AA0;
constexpr uintptr_t kRvaVideoHoverAnim             = 0x00424240;
constexpr uintptr_t kRvaOrigVideoOnApplyInvoke     = 0x00499150;
constexpr uintptr_t kRvaOrigVideoInfoPanelInvoke   = 0x00499250;
constexpr uintptr_t kRvaOrigVideoOnBackInvoke      = 0x004992F0;
constexpr uintptr_t kRvaOrigVideoOnRestoreInvoke   = 0x00499410;
constexpr uintptr_t kRvaOrigVideoTab1FirstInvoke   = 0x00499460;
constexpr uintptr_t kRvaAddSmartScreenBoolToggle   = 0x004DF800;
constexpr uintptr_t kRvaSetChangedOptionVis        = 0x008E0400; // Control::SetChangedOptionVisible(control, uint8_t)

// Writable .srdata CmuiFunc vtable & MSVC thread-safe static init guard RVAs
// for OptionsVideoScreen (0x1404A1FE0 & 0x1404A2910)
constexpr uintptr_t kRvaSrVideoOnApplyVTable       = 0x01A77C28;
constexpr uintptr_t kRvaSrVideoOnApplyGuard        = 0x01A77C48;
constexpr uintptr_t kRvaSrVideoOnBackVTable        = 0x01A77C50;
constexpr uintptr_t kRvaSrVideoOnBackGuard         = 0x01A77C70;
constexpr uintptr_t kRvaSrVideoOnRestoreVTable     = 0x01A77C78;
constexpr uintptr_t kRvaSrVideoOnRestoreGuard      = 0x01A77C98;
constexpr uintptr_t kRvaSrVideoInfoPanelVTable     = 0x01A77CA0;
constexpr uintptr_t kRvaSrVideoInfoPanelGuard      = 0x01A77CC0;
constexpr uintptr_t kRvaSrVideoTab1FirstVTable     = 0x01A77FE8;
constexpr uintptr_t kRvaSrVideoTab1FirstGuard      = 0x01A78008;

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

struct EngineUiString {
    char buf[16];     // Inline SSO buffer when cap < 16
    uint64_t size;
    uint64_t cap;
};
static_assert(sizeof(EngineUiString) == 0x20, "EngineUiString must be 0x20 bytes");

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

using FnCopyQword = void(*)(void* dst, const void* src);
using FnVoidCapture = void(*)(void* capture);
using FnSetToggleValue = uint8_t(*)(void* toggleWidget, uint8_t val);
using FnSetHoverCallback = void(*)(void* toggleWidget, CmuiFunc* cb);
using FnAddSmartScreenBoolToggle = void(*)(
    void* screen,
    void** outWidgetSlot,
    uint8_t tabIdx,
    SmartScreenConfig* cfg,
    EngineUiString* label,
    CmuiFunc* onValueChanged,
    CmuiFunc* postCreateCb
);

struct VideoMenuState {
    SmartScreenConfig* pendingCfg = nullptr;
    void* pendingScreen = nullptr;
    void* currentScreen = nullptr;
    bool injected = false;
    bool suppressToggleCb = false;
    void* skipIntroToggle = nullptr;
};

uintptr_t g_exeBase = 0;
VideoMenuState g_videoUi;

// Static DLL-hosted CmuiFunc vtables
CmuiFuncVtable g_skipIntroChangedVtable{};
CmuiFuncVtable g_skipIntroPostCreateVtable{};
CmuiFuncVtable g_videoHoverVtable{};

void Hook_OnSkipIntroChanged(void* /*capture*/, const uint8_t* newValPtr) {
    if (g_videoUi.suppressToggleCb || !newValPtr) return;
    bool newVal = (*newValPtr != 0);
    auto& cfg = GetSettings();
    if (cfg.skipIntro == newVal) return;

    cfg.skipIntro = newVal;
    SaveSkipIntroToIni(newVal);
    LogInfo("[Menu] Options -> Video -> Basic: Skip Intro -> %s", newVal ? "ON" : "OFF");
}

void* Hook_SkipIntroPostCreate(void* capture, void** /*pPanel*/, const char** /*pElemPath*/, void** /*pRowElem*/) {
    void* screen = capture ? *reinterpret_cast<void* const*>(capture) : nullptr;
    void* toggle = g_videoUi.skipIntroToggle;
    if (!toggle) {
        LogWarn("[Menu] Skip Intro toggle widget pointer was null in postCreate callback.");
        return nullptr;
    }

    // 1. Sync initial Off/On state from settings without writing back to INI, and hide changed_option dot
    auto fnSetToggle = reinterpret_cast<FnSetToggleValue>(g_exeBase + kRvaSetToggleValue);
    bool initVal = GetSettings().skipIntro;
    g_videoUi.suppressToggleCb = true;
    fnSetToggle(toggle, initVal ? 1 : 0);
    g_videoUi.suppressToggleCb = false;
    using FnSetChangedVis = void(*)(void*, uint8_t);
    reinterpret_cast<FnSetChangedVis>(g_exeBase + kRvaSetChangedOptionVis)(toggle, 0);

    // 2. Register native focus/hover animation callback (matches VSync / Motion Blur)
    if (screen) {
        CmuiFunc hoverCb{};
        hoverCb.vtable = &g_videoHoverVtable;
        hoverCb.capture[0] = reinterpret_cast<uint64_t>(screen);
        auto** vt = *reinterpret_cast<void***>(toggle);
        if (vt && vt[18]) {
            reinterpret_cast<FnSetHoverCallback>(vt[18])(toggle, &hoverCb); // +0x90
        }
    }

    LogInfo("[Menu] Created native 'Skip Intro' toggle in Options -> Video -> Basic (init=%s)",
            initVal ? "ON" : "OFF");
    return nullptr;
}

void Hook_VideoInfoPanelCopy(void* dstCapture, const void* srcCapture) {
    auto fnOrigCopy = reinterpret_cast<FnCopyQword>(g_exeBase + kRvaCopyQwordFn);
    fnOrigCopy(dstCapture, srcCapture);

    auto* cfg = reinterpret_cast<SmartScreenConfig*>(
        reinterpret_cast<uintptr_t>(dstCapture) - (offsetof(SmartScreenConfig, infoPanelFn) + 8)
    );
    void* screen = srcCapture ? *reinterpret_cast<void* const*>(srcCapture) : nullptr;

    if (!cfg || !screen) return;
    if (!cfg->infoPanelName || std::strcmp(cfg->infoPanelName, "options_info_panel") != 0) return;
    if (!cfg->tabsBegin || !cfg->tabsEnd) return;
    ptrdiff_t tabCount = cfg->tabsEnd - cfg->tabsBegin;
    if (tabCount != 2) return;

    g_videoUi.pendingCfg = cfg;
    g_videoUi.pendingScreen = screen;
    g_videoUi.currentScreen = screen;
    g_videoUi.injected = false;
    g_videoUi.skipIntroToggle = nullptr;
    RegisterVideoOptionsScreen(screen);
    ResetOptionsComboUiForScreen(screen);
}

void* Hook_VideoInfoPanelInvoke(void* capture, void** pPanel, const char** pElemPath, void** pRowElem) {
    // Fires inside SmartScreen::Instantiate AFTER both Tab 0 (Basic) and Tab 1 (Advanced)
    // have completely populated, and BEFORE any widget is instantiated!
    if (capture) {
        auto* cfg = reinterpret_cast<SmartScreenConfig*>(
            reinterpret_cast<uintptr_t>(capture) - (offsetof(SmartScreenConfig, infoPanelFn) + 8)
        );
        void* screen = *reinterpret_cast<void* const*>(capture);
        if (cfg && screen) {
            RegisterVideoOptionsScreen(screen);
            WrapSmartScreenComboTabs(screen, cfg, 0);
        }
    }
    using FnInfoInvoke = void*(*)(void*, void**, const char**, void**);
    return reinterpret_cast<FnInfoInvoke>(g_exeBase + kRvaOrigVideoInfoPanelInvoke)(
        capture, pPanel, pElemPath, pRowElem);
}

void Hook_VideoOnBack(void* capture) {
    if (HandleOptionsComboBackPressed(g_videoUi.currentScreen)) {
        return;
    }
    auto fnOrigBack = reinterpret_cast<FnVoidCapture>(g_exeBase + kRvaOrigVideoOnBackInvoke);
    fnOrigBack(capture);
}

void Hook_VideoOnApply(void* capture) {
    CloseOptionsComboDropdown(g_videoUi.currentScreen);
    reinterpret_cast<FnVoidCapture>(g_exeBase + kRvaOrigVideoOnApplyInvoke)(capture);
}

void Hook_VideoOnRestore(void* capture) {
    CloseOptionsComboDropdown(g_videoUi.currentScreen);
    reinterpret_cast<FnVoidCapture>(g_exeBase + kRvaOrigVideoOnRestoreInvoke)(capture);
}

void Hook_VideoTab1FirstMove(void* dstCapture, const void* srcCapture) {
    auto fnOrigCopy = reinterpret_cast<FnCopyQword>(g_exeBase + kRvaCopyQwordFn);
    fnOrigCopy(dstCapture, srcCapture);

    // Tab 0 (Basic) is completely populated before Tab 1 (Advanced) adds its first widget.
    // Appending to Tab 0 here avoids any re-entrancy into Tab 0's widget vector.
    if (g_videoUi.injected || !g_videoUi.pendingCfg || !g_videoUi.pendingScreen) {
        return;
    }

    g_videoUi.injected = true;
    SmartScreenConfig* cfg = g_videoUi.pendingCfg;
    void* screen = g_videoUi.pendingScreen;
    g_videoUi.pendingCfg = nullptr;
    g_videoUi.pendingScreen = nullptr;

    EngineUiString label{};
    constexpr const char kLabel[] = "Skip Intro";
    static_assert(sizeof(kLabel) <= sizeof(label.buf), "Label must fit in inline SSO buffer (<16 chars)");
    std::memcpy(label.buf, kLabel, sizeof(kLabel));
    label.size = sizeof(kLabel) - 1;
    label.cap = 15; // Inline SSO: AddSmartScreenBoolToggle will not attempt to free via UI allocator

    CmuiFunc onChanged{};
    onChanged.vtable = &g_skipIntroChangedVtable;
    onChanged.capture[0] = reinterpret_cast<uint64_t>(screen);

    CmuiFunc postCreate{};
    postCreate.vtable = &g_skipIntroPostCreateVtable;
    postCreate.capture[0] = reinterpret_cast<uint64_t>(screen);

    auto fnAddToggle = reinterpret_cast<FnAddSmartScreenBoolToggle>(g_exeBase + kRvaAddSmartScreenBoolToggle);
    fnAddToggle(screen, &g_videoUi.skipIntroToggle, 0 /* Basic tab */, cfg, &label, &onChanged, &postCreate);
    LogInfo("[Menu] Injected native 'Skip Intro' toggle into Options -> Video -> Basic.");
}

void InstallSrdataVtableHook(uintptr_t vtableRva, uintptr_t guardRva,
                             void* invokeFn, void* copyFn, void* moveFn, void* destroyFn) {
    auto* vt = reinterpret_cast<CmuiFuncVtable*>(g_exeBase + vtableRva);
    vt->invoke = invokeFn;
    vt->copy = copyFn;
    vt->move = moveFn;
    vt->destroy = destroyFn;

    auto* guard = reinterpret_cast<volatile int32_t*>(g_exeBase + guardRva);
    *guard = static_cast<int32_t>(0x80000001u);
}

} // namespace

bool InstallVideoOptionsMenuHooks(uintptr_t exeBase) {
    if (exeBase == 0) return false;
    g_exeBase = exeBase;

    void* origNoop = reinterpret_cast<void*>(exeBase + kRvaNoopFn);
    void* origCopyQword = reinterpret_cast<void*>(exeBase + kRvaCopyQwordFn);

    g_skipIntroChangedVtable = {
        reinterpret_cast<void*>(&Hook_OnSkipIntroChanged),
        origCopyQword,
        origCopyQword,
        origNoop
    };
    g_skipIntroPostCreateVtable = {
        reinterpret_cast<void*>(&Hook_SkipIntroPostCreate),
        origCopyQword,
        origCopyQword,
        origNoop
    };
    g_videoHoverVtable = {
        reinterpret_cast<void*>(exeBase + kRvaVideoHoverAnim),
        origCopyQword,
        origCopyQword,
        origNoop
    };

    // Patch writable .srdata CmuiFunc vtables on OptionsVideoScreen (zero .text patching)
    InstallSrdataVtableHook(
        kRvaSrVideoOnApplyVTable,
        kRvaSrVideoOnApplyGuard,
        reinterpret_cast<void*>(&Hook_VideoOnApply),
        origCopyQword,
        origCopyQword,
        origNoop
    );
    InstallSrdataVtableHook(
        kRvaSrVideoOnBackVTable,
        kRvaSrVideoOnBackGuard,
        reinterpret_cast<void*>(&Hook_VideoOnBack),
        origCopyQword,
        origCopyQword,
        origNoop
    );
    InstallSrdataVtableHook(
        kRvaSrVideoOnRestoreVTable,
        kRvaSrVideoOnRestoreGuard,
        reinterpret_cast<void*>(&Hook_VideoOnRestore),
        origCopyQword,
        origCopyQword,
        origNoop
    );
    InstallSrdataVtableHook(
        kRvaSrVideoInfoPanelVTable,
        kRvaSrVideoInfoPanelGuard,
        reinterpret_cast<void*>(&Hook_VideoInfoPanelInvoke),
        reinterpret_cast<void*>(&Hook_VideoInfoPanelCopy),
        origCopyQword,
        origNoop
    );
    InstallSrdataVtableHook(
        kRvaSrVideoTab1FirstVTable,
        kRvaSrVideoTab1FirstGuard,
        reinterpret_cast<void*>(exeBase + kRvaOrigVideoTab1FirstInvoke),
        origCopyQword,
        reinterpret_cast<void*>(&Hook_VideoTab1FirstMove),
        origNoop
    );

    LogInfo("[Menu] Installed Denuvo-safe .srdata hooks for Options -> Video (Basic + Advanced + Skip Intro).");
    return true;
}

} // namespace glmod
