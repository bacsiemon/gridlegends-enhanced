#include "fixes/unfocused_pause.h"
#include "config/settings.h"
#include "core/game_rvas.h"
#include "core/logger.h"

#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include <atomic>
#include <cstdint>

namespace glmod {
namespace {

constexpr uintptr_t kOffAppRootApplication     = 0x070;
constexpr uintptr_t kOffAppRootGameServices    = 0x098;
constexpr uintptr_t kOffGameServicesApp        = 0x078;
constexpr uintptr_t kOffGameServicesAudioMod   = 0x100;
constexpr uintptr_t kOffAudioModSoundObj       = 0x130;
constexpr uintptr_t kOffAudioObjSlotSuspend    = 0x180; // slot 48

constexpr uintptr_t kOffAppWindow              = 0x098;
constexpr uintptr_t kOffAppSystemEventMgr      = 0x0A0;
constexpr uintptr_t kOffWindowIsFocused        = 0x2B3;

constexpr uintptr_t kOffEventFlag              = 0x010;

constexpr uintptr_t kOffEvMgrListSentinel      = 0x060; // sentinel: +0x08 next, +0x10 uint32 eventId, +0x18 vec* (+0x10 beg, +0x18 end)
constexpr uintptr_t kOffEvMgrCriticalSection   = 0x110; // ThreadSafeEventManager only

constexpr size_t    kSysEventMgrVtableSlots    = 9;
constexpr size_t    kSlotDtor                  = 0;
constexpr size_t    kSlotRegisterListener      = 4;
constexpr size_t    kSlotUnregisterListener    = 5;

constexpr uint32_t  kSysEventFocusLost         = 4u;
constexpr uint32_t  kSysEventOverlayOrFocus    = 7u;
constexpr uint32_t  kSysEventFocusPause        = 8u;
constexpr uint32_t  kSysEventWindowFocus       = 11u;

struct SysEventCallback {
    void* fn;
    void* userData;
};

using FnSysEventCallback    = uint32_t(*)(void* userData, void* ev);
using FnSysEventMgrDtor     = void*(*)(void* self, uint32_t flags);
using FnSysEventMgrRegUnreg = void(*)(void* self, uint32_t eventId, const SysEventCallback* cb);

uintptr_t g_exeBase = 0;
std::atomic<bool> g_pauseWhileUnfocused{true};
std::atomic<bool> g_hookInstalled{false};
std::atomic<bool> g_suppressedEvent11FocusLost{false};
std::atomic<uintptr_t> g_windowPtr{0};

bool g_isThreadSafeEvMgr = false;
void* g_origVt = nullptr;
void* g_sysEventVtClone[kSysEventMgrVtableSlots] = {};
FnSysEventMgrDtor g_origDtor = nullptr;
FnSysEventMgrRegUnreg g_origRegister = nullptr;
FnSysEventMgrRegUnreg g_origUnregister = nullptr;

bool SafeReadPtr(uintptr_t addr, uintptr_t* outVal) {
    if (addr < 0x10000 || !outVal) return false;
    __try {
        *outVal = *reinterpret_cast<const uintptr_t*>(addr);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        *outVal = 0;
        return false;
    }
}

bool SafeReadU32(uintptr_t addr, uint32_t* outVal) {
    if (addr < 0x10000 || !outVal) return false;
    __try {
        *outVal = *reinterpret_cast<const uint32_t*>(addr);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        *outVal = 0;
        return false;
    }
}

bool SafeReadU8(uintptr_t addr, uint8_t* outVal) {
    if (addr < 0x10000 || !outVal) return false;
    __try {
        *outVal = *reinterpret_cast<const uint8_t*>(addr);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        *outVal = 0;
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

bool SafeCopyVtable(uintptr_t vtAddr, void** dst, size_t count) {
    if (vtAddr < 0x10000 || !dst) return false;
    __try {
        auto* src = reinterpret_cast<void* const*>(vtAddr);
        for (size_t i = 0; i < count; ++i) {
            dst[i] = src[i];
        }
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool SafeCompareExchangePtr(uintptr_t addr, void* exchange, void* comparand) {
    if (addr < 0x10000) return false;
    __try {
        return InterlockedCompareExchangePointer(
                   reinterpret_cast<PVOID*>(addr), exchange, comparand) == comparand;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool IsGameWindowFocused() {
    uintptr_t win = g_windowPtr.load(std::memory_order_acquire);
    if (win < 0x10000) return true;
    uint8_t focused = 1;
    if (!SafeReadU8(win + kOffWindowIsFocused, &focused)) return true;
    return focused != 0;
}

uint32_t Hook_RaceFlowOnFocusLost(void* raceFlow, void* ev) {
    if (!g_pauseWhileUnfocused.load(std::memory_order_acquire)) {
        if (GetSettings().logVerbose) {
            LogInfo("[UnfocusedPause] Suppressed RaceFlow Event 4 (OnFocusLost) auto-pause.");
        }
        return 0;
    }
    return reinterpret_cast<FnSysEventCallback>(g_exeBase + kRvaRaceFlowOnFocusLost)(raceFlow, ev);
}

uint32_t Hook_RaceFlowOnEvent7(void* raceFlow, void* ev) {
    uint8_t flag = 0;
    if (ev && SafeReadU8(reinterpret_cast<uintptr_t>(ev) + kOffEventFlag, &flag) &&
        flag != 0 && !g_pauseWhileUnfocused.load(std::memory_order_acquire) && !IsGameWindowFocused()) {
        if (GetSettings().logVerbose) {
            LogInfo("[UnfocusedPause] Suppressed RaceFlow Event 7 auto-pause (window unfocused).");
        }
        return 0;
    }
    return reinterpret_cast<FnSysEventCallback>(g_exeBase + kRvaRaceFlowOnEvent7)(raceFlow, ev);
}

uint32_t Hook_GameServicesOnEvent7(void* gameServices, void* ev) {
    uint8_t flag = 0;
    if (ev && SafeReadU8(reinterpret_cast<uintptr_t>(ev) + kOffEventFlag, &flag) &&
        flag != 0 && !g_pauseWhileUnfocused.load(std::memory_order_acquire) && !IsGameWindowFocused()) {
        // Keep GameServices Event 7 non-pause side effects (pre-notify, audio suspend, render proxy),
        // skipping only the InterruptQueue 0x13 pause request.
        reinterpret_cast<void(*)()>(g_exeBase + kRvaEvent7PreNotify)();

        uintptr_t audioMod = 0, audioObj = 0, audioVt = 0, fnSuspend = 0;
        if (SafeReadPtr(reinterpret_cast<uintptr_t>(gameServices) + kOffGameServicesAudioMod, &audioMod) &&
            audioMod >= 0x10000 &&
            SafeReadPtr(audioMod + kOffAudioModSoundObj, &audioObj) && audioObj >= 0x10000 &&
            SafeReadPtr(audioObj, &audioVt) && audioVt >= 0x10000 &&
            SafeReadPtr(audioVt + kOffAudioObjSlotSuspend, &fnSuspend) && fnSuspend >= 0x10000) {
            reinterpret_cast<void(*)(void*)>(fnSuspend)(reinterpret_cast<void*>(audioObj));
        }

        void* proxy[2] = {};
        reinterpret_cast<void*(*)(void*)>(g_exeBase + kRvaRenderProxyCtor)(proxy);
        reinterpret_cast<void(*)(void*, uint8_t)>(g_exeBase + kRvaRenderProxySetFlag)(proxy, 1);
        reinterpret_cast<void(*)(void*)>(g_exeBase + kRvaRenderProxyDtor)(proxy);

        if (GetSettings().logVerbose) {
            LogInfo("[UnfocusedPause] Suppressed GameServices Event 7 InterruptQueue pause (window unfocused).");
        }
        return 0;
    }
    return reinterpret_cast<FnSysEventCallback>(g_exeBase + kRvaGameServicesOnEvent7)(gameServices, ev);
}

uint32_t Hook_GameServicesOnEvent8(void* gameServices, void* ev) {
    uint8_t flag = 0;
    if (ev && SafeReadU8(reinterpret_cast<uintptr_t>(ev) + kOffEventFlag, &flag) &&
        flag != 0 && !g_pauseWhileUnfocused.load(std::memory_order_acquire)) {
        if (GetSettings().logVerbose) {
            LogInfo("[UnfocusedPause] Suppressed GameServices Event 8 auto-pause.");
        }
        return 0;
    }
    return reinterpret_cast<FnSysEventCallback>(g_exeBase + kRvaGameServicesOnEvent8)(gameServices, ev);
}

uint32_t Hook_GameServicesOnEvent11(void* gameServices, void* ev) {
    uint8_t isFocused = 1;
    if (ev && SafeReadU8(reinterpret_cast<uintptr_t>(ev) + kOffEventFlag, &isFocused)) {
        if (isFocused == 0) {
            if (!g_pauseWhileUnfocused.load(std::memory_order_acquire)) {
                g_suppressedEvent11FocusLost.store(true, std::memory_order_release);
                if (GetSettings().logVerbose) {
                    LogInfo("[UnfocusedPause] Suppressed GameServices Event 11 (WindowFocusLost) auto-pause.");
                }
                return 0;
            }
            g_suppressedEvent11FocusLost.store(false, std::memory_order_release);
        } else {
            if (g_suppressedEvent11FocusLost.exchange(false, std::memory_order_acq_rel)) {
                if (GetSettings().logVerbose) {
                    LogInfo("[UnfocusedPause] Skipped paired GameServices Event 11 (WindowFocusGained).");
                }
                return 0;
            }
        }
    }
    return reinterpret_cast<FnSysEventCallback>(g_exeBase + kRvaGameServicesOnEvent11)(gameServices, ev);
}

void* MapListenerFn(uint32_t eventId, void* fn, bool toHook) {
    if (!fn || g_exeBase == 0) return nullptr;
    struct ListenerPair {
        uint32_t eventId;
        uintptr_t origRva;
        void* hookFn;
    };
    const ListenerPair pairs[] = {
        { kSysEventFocusLost,      kRvaRaceFlowOnFocusLost,    reinterpret_cast<void*>(&Hook_RaceFlowOnFocusLost) },
        { kSysEventOverlayOrFocus, kRvaRaceFlowOnEvent7,       reinterpret_cast<void*>(&Hook_RaceFlowOnEvent7) },
        { kSysEventOverlayOrFocus, kRvaGameServicesOnEvent7,   reinterpret_cast<void*>(&Hook_GameServicesOnEvent7) },
        { kSysEventFocusPause,     kRvaGameServicesOnEvent8,   reinterpret_cast<void*>(&Hook_GameServicesOnEvent8) },
        { kSysEventWindowFocus,    kRvaGameServicesOnEvent11,  reinterpret_cast<void*>(&Hook_GameServicesOnEvent11) },
    };
    for (const auto& p : pairs) {
        if (p.eventId != eventId) continue;
        void* origFn = reinterpret_cast<void*>(g_exeBase + p.origRva);
        if (toHook && fn == origFn) return p.hookFn;
        if (!toHook && fn == p.hookFn) return origFn;
    }
    return nullptr;
}

void Hook_RegisterListener(void* self, uint32_t eventId, const SysEventCallback* cb) {
    if (cb) {
        if (void* mapped = MapListenerFn(eventId, cb->fn, true)) {
            SysEventCallback wrapped{mapped, cb->userData};
            g_origRegister(self, eventId, &wrapped);
            LogInfo("[UnfocusedPause] Wrapped Event %u listener 0x%llX (userData=0x%llX).",
                    eventId,
                    static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(cb->fn)),
                    static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(cb->userData)));
            return;
        }
    }
    g_origRegister(self, eventId, cb);
}

void Hook_UnregisterListener(void* self, uint32_t eventId, const SysEventCallback* cb) {
    if (cb) {
        if (void* mapped = MapListenerFn(eventId, cb->fn, true)) {
            SysEventCallback wrapped{mapped, cb->userData};
            g_origUnregister(self, eventId, &wrapped);
            return;
        }
    }
    g_origUnregister(self, eventId, cb);
}

void PatchExistingListeners(uintptr_t sysEventMgr, bool threadSafe, bool install) {
    if (sysEventMgr < 0x10000 || g_exeBase == 0) return;

    using FnLockCS = void(*)(void*);
    if (threadSafe) {
        reinterpret_cast<FnLockCS>(g_exeBase + kRvaElemLockCS)(
            reinterpret_cast<void*>(sysEventMgr + kOffEvMgrCriticalSection));
    }

    const uintptr_t sentinel = sysEventMgr + kOffEvMgrListSentinel;
    uintptr_t cur = 0;
    SafeReadPtr(sentinel + 8, &cur);

    for (int nodeIdx = 0; nodeIdx < 64 && cur >= 0x10000 && cur != sentinel; ++nodeIdx) {
        uint32_t evId = 0;
        uintptr_t vec = 0;
        if (SafeReadU32(cur + 0x10, &evId) && SafeReadPtr(cur + 0x18, &vec) && vec >= 0x10000) {
            uintptr_t beg = 0, end = 0;
            if (SafeReadPtr(vec + 0x10, &beg) && SafeReadPtr(vec + 0x18, &end) &&
                beg >= 0x10000 && end >= beg && (end - beg) <= 64 * sizeof(SysEventCallback)) {
                for (uintptr_t entry = beg; entry + sizeof(SysEventCallback) <= end; entry += sizeof(SysEventCallback)) {
                    uintptr_t fn = 0;
                    if (!SafeReadPtr(entry, &fn)) continue;
                    void* mapped = MapListenerFn(evId, reinterpret_cast<void*>(fn), install);
                    if (mapped && mapped != reinterpret_cast<void*>(fn) && SafeWritePtr(entry, mapped)) {
                        if (install) {
                            uintptr_t ud = 0;
                            SafeReadPtr(entry + 8, &ud);
                            LogInfo("[UnfocusedPause] Patched existing Event %u listener 0x%llX (userData=0x%llX).",
                                    evId,
                                    static_cast<unsigned long long>(fn),
                                    static_cast<unsigned long long>(ud));
                        }
                    }
                }
            }
        }
        uintptr_t next = 0;
        if (!SafeReadPtr(cur + 8, &next)) break;
        cur = next;
    }

    if (threadSafe) {
        reinterpret_cast<FnLockCS>(g_exeBase + kRvaElemUnlockCS)(
            reinterpret_cast<void*>(sysEventMgr + kOffEvMgrCriticalSection));
    }
}

void* Hook_SysEventMgrDtor(void* self, uint32_t flags) {
    if (self) {
        PatchExistingListeners(reinterpret_cast<uintptr_t>(self), g_isThreadSafeEvMgr, false);
        if (g_origVt) {
            SafeWritePtr(reinterpret_cast<uintptr_t>(self), g_origVt);
        }
    }
    g_suppressedEvent11FocusLost.store(false, std::memory_order_release);
    g_hookInstalled.store(false, std::memory_order_release);
    return g_origDtor ? g_origDtor(self, flags) : self;
}

} // namespace

void InitUnfocusedPauseControl(uintptr_t exeBase) {
    g_exeBase = exeBase;
    g_pauseWhileUnfocused.store(GetSettings().pauseWhileUnfocused, std::memory_order_release);
    PollAttachUnfocusedPauseHook();
}

void PollAttachUnfocusedPauseHook() {
    if (g_hookInstalled.load(std::memory_order_acquire) || g_exeBase == 0) {
        return;
    }

    uintptr_t appRoot = 0;
    if (!SafeReadPtr(g_exeBase + kRvaGlobalAppRootPtr, &appRoot) || appRoot < 0x10000) {
        return;
    }

    uintptr_t app = 0;
    if (!SafeReadPtr(appRoot + kOffAppRootApplication, &app) || app < 0x10000) {
        uintptr_t gameServices = 0;
        if (!SafeReadPtr(appRoot + kOffAppRootGameServices, &gameServices) || gameServices < 0x10000) {
            return;
        }
        if (!SafeReadPtr(gameServices + kOffGameServicesApp, &app) || app < 0x10000) {
            return;
        }
    }

    uintptr_t win = 0;
    if (SafeReadPtr(app + kOffAppWindow, &win) && win >= 0x10000) {
        g_windowPtr.store(win, std::memory_order_release);
    }

    uintptr_t sysEventMgr = 0;
    if (!SafeReadPtr(app + kOffAppSystemEventMgr, &sysEventMgr) || sysEventMgr < 0x10000) {
        return;
    }

    uintptr_t vt = 0;
    if (!SafeReadPtr(sysEventMgr, &vt)) {
        return;
    }
    const bool isThreadSafe = (vt == g_exeBase + kRvaThreadSafeEventMgrVTable);
    if (!isThreadSafe && vt != g_exeBase + kRvaEventMgrVTable) {
        return;
    }

    if (!SafeCopyVtable(vt, g_sysEventVtClone, kSysEventMgrVtableSlots)) {
        return;
    }

    g_isThreadSafeEvMgr = isThreadSafe;
    g_origVt = reinterpret_cast<void*>(vt);
    g_origDtor = reinterpret_cast<FnSysEventMgrDtor>(g_sysEventVtClone[kSlotDtor]);
    g_origRegister = reinterpret_cast<FnSysEventMgrRegUnreg>(g_sysEventVtClone[kSlotRegisterListener]);
    g_origUnregister = reinterpret_cast<FnSysEventMgrRegUnreg>(g_sysEventVtClone[kSlotUnregisterListener]);

    g_sysEventVtClone[kSlotDtor] = reinterpret_cast<void*>(&Hook_SysEventMgrDtor);
    g_sysEventVtClone[kSlotRegisterListener] = reinterpret_cast<void*>(&Hook_RegisterListener);
    g_sysEventVtClone[kSlotUnregisterListener] = reinterpret_cast<void*>(&Hook_UnregisterListener);

    if (SafeCompareExchangePtr(sysEventMgr, g_sysEventVtClone, reinterpret_cast<void*>(vt))) {
        g_hookInstalled.store(true, std::memory_order_release);
        LogInfo("[UnfocusedPause] Hooked SystemEventManager @ 0x%llX (vt=0x%llX, win=0x%llX)",
                static_cast<unsigned long long>(sysEventMgr),
                static_cast<unsigned long long>(vt),
                static_cast<unsigned long long>(win));
        PatchExistingListeners(sysEventMgr, isThreadSafe, true);
    }
}

void NotifyPauseWhileUnfocusedChanged(bool pauseWhileUnfocused) {
    g_pauseWhileUnfocused.store(pauseWhileUnfocused, std::memory_order_release);
}

} // namespace glmod
