#include "camera/fov_controller.h"
#include "camera/fov_scanner.h"
#include "config/settings.h"
#include "core/logger.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <mutex>
#include <thread>

namespace glmod {
namespace {

std::atomic<bool> g_stopFlag{false};
std::thread g_workerThread;
HMODULE g_selfModule = nullptr;

bool SafeReadPtr(uintptr_t addr, uintptr_t* outPtr) {
    __try {
        *outPtr = *reinterpret_cast<const uintptr_t*>(addr);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool SafeReadFloat(uintptr_t addr, float* outVal) {
    __try {
        *outVal = *reinterpret_cast<const float*>(addr);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool SafeReadI32(uintptr_t addr, int32_t* outVal) {
    __try {
        *outVal = *reinterpret_cast<const int32_t*>(addr);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool SafeWriteFloat(uintptr_t addr, float val) {
    __try {
        *reinterpret_cast<float*>(addr) = val;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

void FeedbackBeep(DWORD freqHz, DWORD durMs) {
    if (GetSettings().audioFeedback) {
        Beep(freqHz, durMs);
    }
}

bool IsShiftDown() {
    return (GetAsyncKeyState(VK_SHIFT) & 0x8000) != 0;
}

bool WasKeyPressedEdge(int vk, bool& prevState) {
    if (vk <= 0) return false;
    bool down = (GetAsyncKeyState(vk) & 0x8000) != 0;
    bool pressed = down && !prevState;
    prevState = down;
    return pressed;
}

uintptr_t ResolvePointerChain(uintptr_t exeBase, uint64_t baseRva, const std::vector<int64_t>& offsets) {
    if (baseRva == 0 || exeBase == 0) {
        return 0;
    }
    uintptr_t cur = exeBase + static_cast<uintptr_t>(baseRva);
    if (offsets.empty()) {
        return cur;
    }
    for (size_t i = 0; i < offsets.size(); ++i) {
        uintptr_t next = 0;
        if (!SafeReadPtr(cur, &next) || next < 0x10000) {
            return 0;
        }
        cur = static_cast<uintptr_t>(static_cast<int64_t>(next) + offsets[i]);
    }
    return cur;
}

void GetSelfBounds(HMODULE mod, uintptr_t* outBase, size_t* outSize) {
    *outBase = 0;
    *outSize = 0;
    if (!mod) return;
    auto base = reinterpret_cast<uintptr_t>(mod);
    auto dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
    if (dos->e_magic != IMAGE_DOS_SIGNATURE) return;
    auto nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(base + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE) return;
    *outBase = base;
    *outSize = nt->OptionalHeader.SizeOfImage;
}

void WorkerLoop() {
    InitLogger(GetGameDirectory() + L"\\gridlegends_enhanced.log");
    LogInfo("=== gridlegends-enhanced worker started ===");

    uintptr_t exeBase = reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
    uintptr_t selfBase = 0;
    size_t selfSize = 0;
    GetSelfBounds(g_selfModule, &selfBase, &selfSize);
    LogInfo("GridLegends.exe base=0x%llX | d3d12 proxy base=0x%llX (size=0x%zX)",
            static_cast<unsigned long long>(exeBase),
            static_cast<unsigned long long>(selfBase),
            selfSize);

    LoadSettingsFromIni();
    LogInfo("Hotkeys: F6=Toggle | F7/F8=FOV -/+ | F9=Reload INI | F10=FovScan (Shift=Reset) | F11=CamScan (Shift=Reset) | F12=OptionsUI Probe");

    FovScanner scanner;
    uintptr_t discoveredFovAddr = 0;
    uintptr_t discoveredCamAddr = 0;
    int32_t lastLoggedCamId = -999;

    bool prevToggle = false;
    bool prevDec = false;
    bool prevInc = false;
    bool prevReload = false;
    bool prevFovScan = false;
    bool prevCamScan = false;
    bool prevUiProbe = false;

    while (!g_stopFlag.load(std::memory_order_relaxed)) {
        auto& cfg = GetSettings();

        if (WasKeyPressedEdge(cfg.keyReloadConfig, prevReload)) {
            LogInfo("[Hotkey] Reloading INI...");
            LoadSettingsFromIni();
            FeedbackBeep(660, 70);
        }

        if (WasKeyPressedEdge(cfg.keyToggleMod, prevToggle)) {
            cfg.fovOverrideEnabled = !cfg.fovOverrideEnabled;
            LogInfo("[Hotkey] FOV override %s (target=%.3f)",
                    cfg.fovOverrideEnabled ? "ENABLED" : "DISABLED",
                    cfg.targetFovScale);
            FeedbackBeep(cfg.fovOverrideEnabled ? 990 : 440, 70);
        }

        if (WasKeyPressedEdge(cfg.keyFovScanStep, prevFovScan)) {
            if (IsShiftDown()) {
                scanner.ResetFovScan();
                discoveredFovAddr = 0;
                FeedbackBeep(330, 110);
            } else {
                uintptr_t found = scanner.RunNextFovStep(selfBase, selfSize);
                if (found != 0) {
                    discoveredFovAddr = found;
                    float currentVal = 0.0f;
                    if (SafeReadFloat(discoveredFovAddr, &currentVal)) {
                        cfg.targetFovScale = std::clamp(currentVal, cfg.minFovScale, cfg.maxFovScale);
                    }
                    LogInfo("[FOV] Bound live scanner address 0x%llX (current=%.3f). Use F7/F8 to test FOV!",
                            static_cast<unsigned long long>(discoveredFovAddr),
                            cfg.targetFovScale);
                    FeedbackBeep(880, 70);
                    FeedbackBeep(1320, 100);
                } else if (scanner.GetFovCandidateCount() == 0) {
                    FeedbackBeep(260, 140);
                } else {
                    FeedbackBeep(880, 70);
                }
            }
        }

        if (WasKeyPressedEdge(cfg.keyCamScanStep, prevCamScan)) {
            if (IsShiftDown()) {
                scanner.ResetCamScan();
                discoveredCamAddr = 0;
                lastLoggedCamId = -999;
                FeedbackBeep(330, 110);
            } else {
                uintptr_t found = scanner.RunNextCamStep(selfBase, selfSize);
                if (found != 0) {
                    discoveredCamAddr = found;
                    FeedbackBeep(880, 70);
                    FeedbackBeep(1320, 100);
                } else if (scanner.GetCamCandidateCount() == 0) {
                    FeedbackBeep(260, 140);
                } else {
                    FeedbackBeep(780, 70);
                }
            }
        }

        if (WasKeyPressedEdge(cfg.keyUiProbe, prevUiProbe)) {
            FeedbackBeep(660, 60);
            scanner.RunOptionsUiProbe(selfBase, selfSize);
            FeedbackBeep(1100, 90);
        }

        uintptr_t activeFovAddr = ResolvePointerChain(exeBase, cfg.pointerBaseRva, cfg.pointerOffsets);
        if (activeFovAddr == 0) {
            activeFovAddr = discoveredFovAddr;
        }

        uintptr_t activeCamAddr = ResolvePointerChain(exeBase, cfg.activeCamBaseRva, cfg.activeCamOffsets);
        if (activeCamAddr == 0) {
            activeCamAddr = discoveredCamAddr;
        }
        if (activeCamAddr != 0) {
            int32_t camId = -1;
            if (SafeReadI32(activeCamAddr, &camId) && camId != lastLoggedCamId) {
                lastLoggedCamId = camId;
                LogInfo("[Camera] Active Camera ID changed -> %d (addr=0x%llX)",
                        camId, static_cast<unsigned long long>(activeCamAddr));
            }
        }

        bool adjusted = false;
        if (WasKeyPressedEdge(cfg.keyDecreaseFov, prevDec)) {
            cfg.targetFovScale = std::clamp(cfg.targetFovScale - cfg.fovStep, cfg.minFovScale, cfg.maxFovScale);
            if (activeFovAddr != 0) cfg.fovOverrideEnabled = true;
            adjusted = true;
        }
        if (WasKeyPressedEdge(cfg.keyIncreaseFov, prevInc)) {
            cfg.targetFovScale = std::clamp(cfg.targetFovScale + cfg.fovStep, cfg.minFovScale, cfg.maxFovScale);
            if (activeFovAddr != 0) cfg.fovOverrideEnabled = true;
            adjusted = true;
        }
        if (adjusted) {
            LogInfo("[Hotkey] TargetFovScale=%.3f (override=%d, addr=0x%llX)",
                    cfg.targetFovScale,
                    cfg.fovOverrideEnabled ? 1 : 0,
                    static_cast<unsigned long long>(activeFovAddr));
            SaveFovScaleToIni(cfg.targetFovScale);
            FeedbackBeep(1040, 45);
        }

        if (cfg.enabled && cfg.fovOverrideEnabled && activeFovAddr != 0) {
            float curVal = 0.0f;
            if (SafeReadFloat(activeFovAddr, &curVal)) {
                if (std::fabs(curVal - cfg.targetFovScale) > 1e-4f) {
                    SafeWriteFloat(activeFovAddr, cfg.targetFovScale);
                }
            }
        }

        Sleep(static_cast<DWORD>(cfg.pollIntervalMs));
    }

    LogInfo("=== gridlegends-enhanced worker stopped ===");
    ShutdownLogger();
}

} // namespace

void StartModWorker(HMODULE selfModule) {
    static std::once_flag s_startOnce;
    std::call_once(s_startOnce, [selfModule]() {
        g_selfModule = selfModule;
        g_stopFlag.store(false, std::memory_order_relaxed);
        g_workerThread = std::thread(WorkerLoop);
    });
}

void StopModWorker() {
    g_stopFlag.store(true, std::memory_order_relaxed);
    if (g_workerThread.joinable()) {
        g_workerThread.join();
    }
}

} // namespace glmod
