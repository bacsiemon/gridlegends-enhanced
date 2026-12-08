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

bool SafeWriteFloat(uintptr_t addr, float val) {
    __try {
        *reinterpret_cast<float*>(addr) = val;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool WasKeyPressedEdge(int vk, bool& prevState) {
    if (vk <= 0) return false;
    bool down = (GetAsyncKeyState(vk) & 0x8000) != 0;
    bool pressed = down && !prevState;
    prevState = down;
    return pressed;
}

uintptr_t ResolveConfiguredPointer(uintptr_t exeBase) {
    const auto& cfg = GetSettings();
    if (cfg.pointerBaseRva == 0 || exeBase == 0) {
        return 0;
    }
    uintptr_t cur = exeBase + static_cast<uintptr_t>(cfg.pointerBaseRva);
    if (cfg.pointerOffsets.empty()) {
        // Direct static float at GridLegends.exe + BaseRva
        return cur;
    }
    for (size_t i = 0; i < cfg.pointerOffsets.size(); ++i) {
        uintptr_t next = 0;
        if (!SafeReadPtr(cur, &next) || next < 0x10000) {
            return 0;
        }
        cur = static_cast<uintptr_t>(static_cast<int64_t>(next) + cfg.pointerOffsets[i]);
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

    FovScanner scanner;
    uintptr_t discoveredFovAddr = 0;

    bool prevToggle = false;
    bool prevDec = false;
    bool prevInc = false;
    bool prevReload = false;
    bool prevScanStep = false;
    bool prevScanReset = false;

    while (!g_stopFlag.load(std::memory_order_relaxed)) {
        auto& cfg = GetSettings();

        if (WasKeyPressedEdge(cfg.keyReloadConfig, prevReload)) {
            LogInfo("[Hotkey] Reloading INI...");
            LoadSettingsFromIni();
        }

        if (WasKeyPressedEdge(cfg.keyToggleMod, prevToggle)) {
            cfg.fovOverrideEnabled = !cfg.fovOverrideEnabled;
            LogInfo("[Hotkey] FOV override %s (target=%.3f)",
                    cfg.fovOverrideEnabled ? "ENABLED" : "DISABLED",
                    cfg.targetFovScale);
        }

        if (WasKeyPressedEdge(cfg.keyScanReset, prevScanReset)) {
            scanner.Reset();
            discoveredFovAddr = 0;
        }

        if (WasKeyPressedEdge(cfg.keyScanStep, prevScanStep)) {
            uintptr_t found = scanner.RunNextStep(selfBase, selfSize);
            if (found != 0) {
                discoveredFovAddr = found;
                float currentVal = 0.0f;
                if (SafeReadFloat(discoveredFovAddr, &currentVal)) {
                    cfg.targetFovScale = std::clamp(currentVal, cfg.minFovScale, cfg.maxFovScale);
                }
                LogInfo("[FOV] Bound live scanner address 0x%llX (current=%.3f). Use F7/F8 to test FOV!",
                        static_cast<unsigned long long>(discoveredFovAddr),
                        cfg.targetFovScale);
            }
        }

        uintptr_t activeAddr = ResolveConfiguredPointer(exeBase);
        if (activeAddr == 0) {
            activeAddr = discoveredFovAddr;
        }

        bool adjusted = false;
        if (WasKeyPressedEdge(cfg.keyDecreaseFov, prevDec)) {
            cfg.targetFovScale = std::clamp(cfg.targetFovScale - cfg.fovStep, cfg.minFovScale, cfg.maxFovScale);
            if (activeAddr != 0) cfg.fovOverrideEnabled = true;
            adjusted = true;
        }
        if (WasKeyPressedEdge(cfg.keyIncreaseFov, prevInc)) {
            cfg.targetFovScale = std::clamp(cfg.targetFovScale + cfg.fovStep, cfg.minFovScale, cfg.maxFovScale);
            if (activeAddr != 0) cfg.fovOverrideEnabled = true;
            adjusted = true;
        }
        if (adjusted) {
            LogInfo("[Hotkey] TargetFovScale=%.3f (override=%d, addr=0x%llX)",
                    cfg.targetFovScale,
                    cfg.fovOverrideEnabled ? 1 : 0,
                    static_cast<unsigned long long>(activeAddr));
            SaveFovScaleToIni(cfg.targetFovScale);
        }

        if (cfg.enabled && cfg.fovOverrideEnabled && activeAddr != 0) {
            float curVal = 0.0f;
            if (SafeReadFloat(activeAddr, &curVal)) {
                if (std::fabs(curVal - cfg.targetFovScale) > 1e-4f) {
                    SafeWriteFloat(activeAddr, cfg.targetFovScale);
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
