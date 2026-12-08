#include "menus/intro_skip.h"
#include "config/settings.h"
#include "core/logger.h"

#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include <cstdint>
#include <cstring>

namespace glmod {
namespace {

// Verified RVAs in GridLegends.exe (base 0x140000000, size 438845000)
constexpr uintptr_t kRvaAudioSystemSetState      = 0x0015D100;
constexpr uintptr_t kRvaBootFactoryMoveDefault   = 0x0026B270;
constexpr uintptr_t kRvaBootFactoryDestroyDef    = 0x0026B4D0;
constexpr uintptr_t kRvaSplashOnStartPressed     = 0x004E3D80; // calls 0x4E4CA0(screen), sets result=1, disables input
constexpr uintptr_t kRvaOrigCreateAntiEpileptic  = 0x00603BE0;
constexpr uintptr_t kRvaOrigCreateSplashScreen   = 0x00603C90;
constexpr uintptr_t kRvaOrigCreateLegalScreen    = 0x00603EA0;
constexpr uintptr_t kRvaOrigVideoFactoryMove     = 0x00603F50;
constexpr uintptr_t kRvaOrigCreateVideoScreen    = 0x00603FA0;
constexpr uintptr_t kRvaOrigVideoFactoryDestroy  = 0x00604050;
constexpr uintptr_t kRvaAudioSystemVTable        = 0x014905C8;

// Global singleton pointers in .srdata
constexpr uintptr_t kRvaAudioSystemPtr           = 0x01A15550;

// Writable .srdata BootFlow screen factory CmuiFunc vtables & MSVC init guards
constexpr uintptr_t kRvaSrBootVideoVTable        = 0x01A8D6B8;
constexpr uintptr_t kRvaSrBootVideoGuard         = 0x01A8D6D8;
constexpr uintptr_t kRvaSrBootEpilepticVTable    = 0x01A8D6E0;
constexpr uintptr_t kRvaSrBootEpilepticGuard     = 0x01A8D700;
constexpr uintptr_t kRvaSrBootLegalVTable        = 0x01A8D708;
constexpr uintptr_t kRvaSrBootLegalGuard         = 0x01A8D728;
constexpr uintptr_t kRvaSrBootSplashVTable       = 0x01A8D730;
constexpr uintptr_t kRvaSrBootSplashGuard        = 0x01A8D750;

// Verified object field offsets
constexpr uintptr_t kOffVideoCaptureParams       = 0x008; // VideoScreenParams* inside factory capture
constexpr uintptr_t kOffVideoParamsScreenName    = 0x008; // const char* screenName
constexpr uintptr_t kOffVideoParamsCount         = 0x030; // int32_t videoCount
constexpr uintptr_t kOffScreenState              = 0x1B8; // int32_t (2 = Open; checked by VideoScreen::Update @ 0x502BBE)
constexpr uintptr_t kOffScreenOpenAnimCounter    = 0x1D0; // int32_t (>0 while opening)
constexpr uintptr_t kOffScreenResultCode         = 0x268; // int32_t (-1 = None, 0 = MouseClick, 1 = StartPressed)
constexpr uintptr_t kOffTimedScreenTimerSec      = 0x270; // float remaining display time (LegalScreen / AntiEpilepticScreen)
constexpr uintptr_t kOffAudioSystemState         = 0x800; // int32_t (1 = Set_State__boot, 2 = Set_State__splash, 3 = Set_State_FE_Main)

constexpr int32_t kScreenStateOpen               = 2;
constexpr int32_t kAudioStateBoot                = 1;
constexpr int32_t kAudioStateSplash              = 2;

// Screen primary vtables (VideoScreen 0x14EDE60, AntiEpileptic 0x14D3F48,
// LegalScreen 0x14DD7D0, SplashScreen 0x14EA8A0) all share 38 slots (0..37).
constexpr size_t kScreenVtableSlotCount          = 38;
constexpr size_t kScreenVtableSlotDtor           = 1;     // +0x08
constexpr size_t kScreenVtableSlotUpdate         = 14;    // +0x70
constexpr size_t kScreenVtableSlotOpenAnim       = 28;    // +0xE0 GetOpenAnimName()
constexpr size_t kScreenVtableSlotCloseAnim      = 29;    // +0xE8 GetCloseAnimName()

struct CmuiFuncVtable {
    void* invoke;
    void* copy;
    void* move;
    void* destroy;
};

using FnScreenFactory        = void**(*)(void** outScreenPtr, void* capture);
using FnScreenUpdate         = void(*)(void* screen, float dt);
using FnScreenDtor           = void*(*)(void* screen, uint32_t flags);
using FnSplashOnStartPressed = void(*)(void* captureWithScreenPtr);
using FnAudioSystemSetState  = void(*)(void* audioSystem, int32_t state);

uintptr_t g_exeBase = 0;
bool g_skippedSplashOnce = false;
bool g_loggedSplashWait = false;

void* g_origVideoVtable = nullptr;
void* g_videoVtableClone[kScreenVtableSlotCount] = {};

void* g_origLegalVtable = nullptr;
void* g_legalVtableClone[kScreenVtableSlotCount] = {};

void* g_origEpilepticVtable = nullptr;
void* g_epilepticVtableClone[kScreenVtableSlotCount] = {};

void* g_origSplashVtable = nullptr;
void* g_splashVtableClone[kScreenVtableSlotCount] = {};

bool SafeReadPtr(uintptr_t addr, uintptr_t* outPtr) {
    if (addr < 0x10000) return false;
    __try {
        *outPtr = *reinterpret_cast<const uintptr_t*>(addr);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool SafeReadInt32(uintptr_t addr, int32_t* outVal) {
    if (addr < 0x10000) return false;
    __try {
        *outVal = *reinterpret_cast<const int32_t*>(addr);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool SafeWriteInt32(uintptr_t addr, int32_t val) {
    if (addr < 0x10000) return false;
    __try {
        *reinterpret_cast<int32_t*>(addr) = val;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool SafeWriteFloat(uintptr_t addr, float val) {
    if (addr < 0x10000) return false;
    __try {
        *reinterpret_cast<float*>(addr) = val;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool SafeWritePtr(uintptr_t addr, void* val) {
    if (addr < 0x10000) return false;
    __try {
        *reinterpret_cast<void**>(addr) = val;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool SafeEqualsCStr(uintptr_t strAddr, const char* expected) {
    if (strAddr < 0x10000 || !expected) return false;
    __try {
        return std::strcmp(reinterpret_cast<const char*>(strAddr), expected) == 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool SafeCloneVtable(void* origVtable, void** dst, size_t count) {
    if (!origVtable || !dst || count == 0) return false;
    __try {
        std::memcpy(dst, origVtable, count * sizeof(void*));
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool ShouldSkipIntro() {
    const auto& cfg = GetSettings();
    return cfg.enabled && cfg.skipIntro;
}

// Ensures AudioSystem transitions out of Set_State__boot (bankGroup 1: boot_structures.bnk)
// into Set_State__splash (bankGroup 2: FE banks including structures_persistent.bnk + music_fe.bnk).
// Set_State_FE_Main only exists in structures_persistent.bnk; if AudioSystem is still in state 1
// when FrontendFlow::OnStart calls SetState(3), BankMgr starts loading bankGroup 2 asynchronously
// while Set_State_FE_Main is posted immediately and silently dropped by Wwise (leaving menu music silent).
void EnsureSplashAudioState(const char* context) {
    if (g_exeBase == 0) return;

    uintptr_t audioAddr = 0;
    uintptr_t vtableAddr = 0;
    int32_t audioState = 0;
    if (!SafeReadPtr(g_exeBase + kRvaAudioSystemPtr, &audioAddr) || audioAddr < 0x10000) {
        return;
    }
    if (!SafeReadPtr(audioAddr, &vtableAddr) || vtableAddr != g_exeBase + kRvaAudioSystemVTable) {
        return;
    }
    if (!SafeReadInt32(audioAddr + kOffAudioSystemState, &audioState)) {
        return;
    }

    if (audioState == kAudioStateBoot) {
        auto fnSetState = reinterpret_cast<FnAudioSystemSetState>(g_exeBase + kRvaAudioSystemSetState);
        fnSetState(reinterpret_cast<void*>(audioAddr), kAudioStateSplash);
        int32_t newState = audioState;
        SafeReadInt32(audioAddr + kOffAudioSystemState, &newState);
        LogInfo("[IntroSkip] Preloaded FE audio banks via Set_State__splash (%s: state %d -> %d).",
                context ? context : "boot", audioState, newState);
    }
}

// Non-existent visual state name: ScreenManager::0x517600 returns nullptr, causing
// 0x51855F -> 0x518732 (immediate open) and 0x518E8F (skip close animation).
// Prevents codemasters_splash_screen's screen_open trigger from playing cm_logo.video
// (whose cm_logo.xml fires Set_State_video_game_music_off and mutes all game music)
// and eliminates warning.uitemplate's 2.0s solid-black screen_close delay.
const char* Hook_SkipAnimName(void* /*screen*/) {
    return "__glmod_skip";
}

void* RestoreAndCallDtor(void* screen, uint32_t flags, void* origVt) {
    if (screen && origVt) {
        SafeWritePtr(reinterpret_cast<uintptr_t>(screen), origVt);
        auto fnOrigDtor = reinterpret_cast<FnScreenDtor>(
            reinterpret_cast<void**>(origVt)[kScreenVtableSlotDtor]
        );
        if (fnOrigDtor) {
            return fnOrigDtor(screen, flags);
        }
    }
    return screen;
}

void* Hook_VideoScreenDtor(void* screen, uint32_t flags) {
    return RestoreAndCallDtor(screen, flags, g_origVideoVtable);
}

void* Hook_LegalScreenDtor(void* screen, uint32_t flags) {
    return RestoreAndCallDtor(screen, flags, g_origLegalVtable);
}

void* Hook_EpilepticScreenDtor(void* screen, uint32_t flags) {
    return RestoreAndCallDtor(screen, flags, g_origEpilepticVtable);
}

void* Hook_SplashScreenDtor(void* screen, uint32_t flags) {
    return RestoreAndCallDtor(screen, flags, g_origSplashVtable);
}

bool InstallNoAnimVtable(void* screen, void*& origVtSlot, void** vtClone, FnScreenDtor dtorHook) {
    if (!screen || !vtClone || !dtorHook) return false;
    uintptr_t screenAddr = reinterpret_cast<uintptr_t>(screen);
    uintptr_t origVtAddr = 0;
    if (!SafeReadPtr(screenAddr, &origVtAddr) || origVtAddr < 0x10000) {
        return false;
    }
    void* origVt = reinterpret_cast<void*>(origVtAddr);
    if (!SafeCloneVtable(origVt, vtClone, kScreenVtableSlotCount)) {
        return false;
    }
    origVtSlot = origVt;
    vtClone[kScreenVtableSlotDtor] = reinterpret_cast<void*>(dtorHook);
    vtClone[kScreenVtableSlotOpenAnim] = reinterpret_cast<void*>(&Hook_SkipAnimName);
    vtClone[kScreenVtableSlotCloseAnim] = reinterpret_cast<void*>(&Hook_SkipAnimName);
    return SafeWritePtr(screenAddr, vtClone);
}

void Hook_SplashScreenUpdate(void* screen, float dt) {
    void* origVt = g_origSplashVtable;
    if (origVt) {
        auto fnOrigUpdate = reinterpret_cast<FnScreenUpdate>(
            reinterpret_cast<void**>(origVt)[kScreenVtableSlotUpdate]
        );
        if (fnOrigUpdate) {
            fnOrigUpdate(screen, dt);
        }
    }

    if (!screen || g_skippedSplashOnce) {
        if (screen && origVt) {
            SafeWritePtr(reinterpret_cast<uintptr_t>(screen), origVt);
        }
        return;
    }

    const uintptr_t screenAddr = reinterpret_cast<uintptr_t>(screen);
    int32_t screenState = 0;
    int32_t openAnim = 1;
    int32_t result = -1;
    if (!SafeReadInt32(screenAddr + kOffScreenState, &screenState) ||
        !SafeReadInt32(screenAddr + kOffScreenOpenAnimCounter, &openAnim) ||
        !SafeReadInt32(screenAddr + kOffScreenResultCode, &result)) {
        return;
    }

    // Wait until SplashScreen finishes opening (ScreenState == 2 / Open) so its splash
    // artwork fades in cleanly and remains visible behind "Connecting to online servers"
    // and FrontendScene streaming instead of leaving a black screen.
    if (screenState != kScreenStateOpen || openAnim > 0) {
        if (!g_loggedSplashWait) {
            g_loggedSplashWait = true;
            LogInfo("[IntroSkip] Waiting for SplashScreen to open (state=%d, openAnim=%d).",
                    screenState, openAnim);
        }
        return;
    }

    if (result == -1) {
        g_skippedSplashOnce = true;
        if (origVt) {
            SafeWritePtr(screenAddr, origVt);
        }

        EnsureSplashAudioState("SplashScreen::Update");

        // Invoke the native Start-Pressed handler (0x4E3D80), which runs 0x4E4CA0(screen),
        // sets result = 1, and disables input — identical to pressing Start/Enter.
        void* capture = screen;
        auto fnOnStartPressed = reinterpret_cast<FnSplashOnStartPressed>(g_exeBase + kRvaSplashOnStartPressed);
        fnOnStartPressed(&capture);
        LogInfo("[IntroSkip] Auto-confirmed SplashScreen via native handler (state=%d) -> proceeding to online servers.",
                screenState);
    }
}

void** Hook_CreateVideoScreen(void** outScreenPtr, void* capture) {
    bool isCmSplash = false;
    if (ShouldSkipIntro() && capture) {
        uintptr_t paramsAddr = 0;
        uintptr_t nameAddr = 0;
        if (SafeReadPtr(reinterpret_cast<uintptr_t>(capture) + kOffVideoCaptureParams, &paramsAddr) &&
            SafeReadPtr(paramsAddr + kOffVideoParamsScreenName, &nameAddr) &&
            SafeEqualsCStr(nameAddr, "codemasters_splash_screen")) {
            isCmSplash = true;
            SafeWriteInt32(paramsAddr + kOffVideoParamsCount, 0);
            LogInfo("[IntroSkip] Skipped Codemasters logo video (codemasters_splash_screen).");
            EnsureSplashAudioState("CreateVideoScreen");
        }
    }

    auto fnOrig = reinterpret_cast<FnScreenFactory>(g_exeBase + kRvaOrigCreateVideoScreen);
    void** ret = fnOrig(outScreenPtr, capture);

    if (isCmSplash && ret && *ret) {
        InstallNoAnimVtable(*ret, g_origVideoVtable, g_videoVtableClone, &Hook_VideoScreenDtor);
    }
    return ret;
}

void** Hook_CreateLegalScreen(void** outScreenPtr, void* capture) {
    auto fnOrig = reinterpret_cast<FnScreenFactory>(g_exeBase + kRvaOrigCreateLegalScreen);
    void** ret = fnOrig(outScreenPtr, capture);

    if (ShouldSkipIntro() && ret && *ret) {
        SafeWriteFloat(reinterpret_cast<uintptr_t>(*ret) + kOffTimedScreenTimerSec, 0.0f);
        InstallNoAnimVtable(*ret, g_origLegalVtable, g_legalVtableClone, &Hook_LegalScreenDtor);
        LogInfo("[IntroSkip] Skipped LegalScreen (timer -> 0.0s, animations bypassed).");
    }
    return ret;
}

void** Hook_CreateAntiEpilepticScreen(void** outScreenPtr, void* capture) {
    auto fnOrig = reinterpret_cast<FnScreenFactory>(g_exeBase + kRvaOrigCreateAntiEpileptic);
    void** ret = fnOrig(outScreenPtr, capture);

    if (ShouldSkipIntro() && ret && *ret) {
        SafeWriteFloat(reinterpret_cast<uintptr_t>(*ret) + kOffTimedScreenTimerSec, 0.0f);
        InstallNoAnimVtable(*ret, g_origEpilepticVtable, g_epilepticVtableClone, &Hook_EpilepticScreenDtor);
        LogInfo("[IntroSkip] Skipped AntiEpilepticScreen (timer -> 0.0s, animations bypassed).");
    }
    return ret;
}

void** Hook_CreateSplashScreen(void** outScreenPtr, void* capture) {
    auto fnOrig = reinterpret_cast<FnScreenFactory>(g_exeBase + kRvaOrigCreateSplashScreen);
    void** ret = fnOrig(outScreenPtr, capture);

    if (ShouldSkipIntro() && !g_skippedSplashOnce && ret && *ret) {
        uintptr_t screenAddr = reinterpret_cast<uintptr_t>(*ret);
        uintptr_t origVtAddr = 0;
        if (SafeReadPtr(screenAddr, &origVtAddr) && origVtAddr >= 0x10000) {
            void* origVt = reinterpret_cast<void*>(origVtAddr);
            if (SafeCloneVtable(origVt, g_splashVtableClone, kScreenVtableSlotCount)) {
                g_origSplashVtable = origVt;
                g_splashVtableClone[kScreenVtableSlotDtor] = reinterpret_cast<void*>(&Hook_SplashScreenDtor);
                g_splashVtableClone[kScreenVtableSlotUpdate] = reinterpret_cast<void*>(&Hook_SplashScreenUpdate);
                SafeWritePtr(screenAddr, g_splashVtableClone);
                LogInfo("[IntroSkip] Armed SplashScreen auto-continue for initial boot.");
            }
        }
    }
    return ret;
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

bool InstallSkipIntroHooks(uintptr_t exeBase) {
    if (exeBase == 0) return false;
    g_exeBase = exeBase;

    void* moveDefault = reinterpret_cast<void*>(exeBase + kRvaBootFactoryMoveDefault);
    void* destroyDefault = reinterpret_cast<void*>(exeBase + kRvaBootFactoryDestroyDef);

    InstallSrdataVtableHook(
        kRvaSrBootVideoVTable,
        kRvaSrBootVideoGuard,
        reinterpret_cast<void*>(&Hook_CreateVideoScreen),
        nullptr,
        reinterpret_cast<void*>(exeBase + kRvaOrigVideoFactoryMove),
        reinterpret_cast<void*>(exeBase + kRvaOrigVideoFactoryDestroy)
    );
    InstallSrdataVtableHook(
        kRvaSrBootEpilepticVTable,
        kRvaSrBootEpilepticGuard,
        reinterpret_cast<void*>(&Hook_CreateAntiEpilepticScreen),
        nullptr,
        moveDefault,
        destroyDefault
    );
    InstallSrdataVtableHook(
        kRvaSrBootLegalVTable,
        kRvaSrBootLegalGuard,
        reinterpret_cast<void*>(&Hook_CreateLegalScreen),
        nullptr,
        moveDefault,
        destroyDefault
    );
    InstallSrdataVtableHook(
        kRvaSrBootSplashVTable,
        kRvaSrBootSplashGuard,
        reinterpret_cast<void*>(&Hook_CreateSplashScreen),
        nullptr,
        moveDefault,
        destroyDefault
    );

    LogInfo("[IntroSkip] Installed Denuvo-safe .srdata BootFlow intro skip hooks (SkipIntro=%s).",
            GetSettings().skipIntro ? "ON" : "OFF");
    return true;
}

} // namespace glmod
