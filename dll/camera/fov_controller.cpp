#include "camera/fov_controller.h"
#include "config/settings.h"
#include "core/logger.h"
#include "menus/gameplay_fov_menu.h"
#include "menus/intro_skip.h"
#include "menus/video_options_menu.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <mutex>
#include <thread>
#include <unordered_map>

namespace glmod {
namespace {

constexpr uintptr_t kRvaGameplayGlobal  = 0x24051B0;
constexpr uintptr_t kRvaNeCameraVTable  = 0x182EF58;
constexpr uintptr_t kOffActiveCamera    = 0x0E0;
constexpr uintptr_t kOffCamNameStr      = 0x098;
constexpr uintptr_t kOffCamOutFrustW    = 0x194;
constexpr uintptr_t kOffCamOutFrustH    = 0x198;
constexpr uintptr_t kOffCamBehaviour    = 0x1E0;
constexpr uintptr_t kOffBehaviourObj    = 0x020;
constexpr uintptr_t kOffBehFovRad       = 0x01C; // overwritten every frame from +0x24/+0x28/+0x2C
constexpr uintptr_t kOffBehFovMinDeg    = 0x024; // int32_t horizontal FOV min (deg)
constexpr uintptr_t kOffBehFovMaxDeg    = 0x028; // int32_t horizontal FOV max (deg)
constexpr uintptr_t kOffBehFovMidDeg    = 0x02C; // int32_t horizontal FOV mid/base (deg)
constexpr uintptr_t kOffBehOutFovRad    = 0x150; // float live output FOV (rad) incl. dynamic speed delta

constexpr float kDegToRad = 3.14159265358979323846f / 180.0f;
constexpr float kRadToDeg = 180.0f / 3.14159265358979323846f;

struct VanillaFovTriple {
    int32_t minDeg;
    int32_t maxDeg;
    int32_t midDeg;
};

std::atomic<bool> g_stopFlag{false};
std::thread g_workerThread;
HMODULE g_selfModule = nullptr;

std::mutex g_camCacheMutex;
std::unordered_map<uintptr_t, VanillaFovTriple> g_vanillaFovByBeh;
std::atomic<int> g_lastActiveSlot{-1};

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

bool SafeReadInt32(uintptr_t addr, int32_t* outVal) {
    __try {
        *outVal = *reinterpret_cast<const int32_t*>(addr);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool SafeWriteInt32(uintptr_t addr, int32_t val) {
    __try {
        *reinterpret_cast<int32_t*>(addr) = val;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool SafeReadCStr(uintptr_t addr, char* dst, size_t maxLen) {
    if (addr < 0x10000 || maxLen == 0) return false;
    __try {
        const char* src = reinterpret_cast<const char*>(addr);
        size_t i = 0;
        for (; i + 1 < maxLen; ++i) {
            char c = src[i];
            dst[i] = c;
            if (c == '\0') return true;
        }
        dst[maxLen - 1] = '\0';
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        dst[0] = '\0';
        return false;
    }
}

void FeedbackBeep(DWORD freqHz, DWORD durMs) {
    if (GetSettings().audioFeedback) {
        Beep(freqHz, durMs);
    }
}

bool WasKeyPressedEdge(int vk, bool& prevState) {
    if (vk <= 0) return false;
    bool down = (GetAsyncKeyState(vk) & 0x8000) != 0;
    bool pressed = down && !prevState;
    prevState = down;
    return pressed;
}

bool StartsWith(const char* s, const char* prefix) {
    return std::strncmp(s, prefix, std::strlen(prefix)) == 0;
}

int ClassifyPlayerCameraName(const char* name) {
    // Only touch player driving cameras: "car_0!general$Cam..."
    const char* marker = std::strstr(name, "car_0!general$");
    if (!marker) return -1;
    const char* cam = marker + std::strlen("car_0!general$");

    // Ignore replay / frontend / transition cameras
    if (StartsWith(cam, "CamRep") || StartsWith(cam, "FETrans")) return -1;

    if (StartsWith(cam, "CamBumper")) return CAM_BUMPER;
    if (StartsWith(cam, "CamBonnet")) return CAM_BONNET;
    if (StartsWith(cam, "CamDash")) return CAM_DASH;
    if (StartsWith(cam, "CamPillar")) return CAM_PILLAR;
    if (StartsWith(cam, "CamInterior") || StartsWith(cam, "CamCockpit")) return CAM_COCKPIT;
    if (StartsWith(cam, "CamChaseFar")) return CAM_CHASE_FAR;
    if (StartsWith(cam, "CamChase")) return CAM_CHASE_NEAR;
    return -1;
}

void ApplyActiveCameraFov(uintptr_t exeBase, uintptr_t& lastCamPtr, int& lastSlot, int32_t& lastWrittenDeg) {
    uintptr_t globalObj = 0;
    if (!SafeReadPtr(exeBase + kRvaGameplayGlobal, &globalObj) || globalObj < 0x10000) {
        return;
    }

    uintptr_t activeCam = 0;
    if (!SafeReadPtr(globalObj + kOffActiveCamera, &activeCam) || activeCam < 0x10000) {
        return;
    }

    uintptr_t vtable = 0;
    if (!SafeReadPtr(activeCam, &vtable) || vtable != exeBase + kRvaNeCameraVTable) {
        return;
    }

    uintptr_t namePtr = 0;
    if (!SafeReadPtr(activeCam + kOffCamNameStr, &namePtr) || namePtr < 0x10000) {
        return;
    }

    char camName[128]{};
    if (!SafeReadCStr(namePtr, camName, sizeof(camName))) {
        return;
    }

    int slot = ClassifyPlayerCameraName(camName);
    if (slot < 0) {
        g_lastActiveSlot.store(-1, std::memory_order_relaxed);
        return;
    }
    g_lastActiveSlot.store(slot, std::memory_order_relaxed);

    uintptr_t behComp = 0;
    if (!SafeReadPtr(activeCam + kOffCamBehaviour, &behComp) || behComp < 0x10000) {
        return;
    }

    uintptr_t behObj = 0;
    if (!SafeReadPtr(behComp + kOffBehaviourObj, &behObj) || behObj < 0x10000) {
        return;
    }

    int32_t curMin = 0, curMax = 0, curMid = 0;
    if (!SafeReadInt32(behObj + kOffBehFovMinDeg, &curMin) ||
        !SafeReadInt32(behObj + kOffBehFovMaxDeg, &curMax) ||
        !SafeReadInt32(behObj + kOffBehFovMidDeg, &curMid)) {
        return;
    }
    if (curMin < 15 || curMin > 165 || curMax < 15 || curMax > 165 || curMid < 15 || curMid > 165) {
        return;
    }

    VanillaFovTriple vanilla{curMin, curMax, curMid};
    {
        std::lock_guard<std::mutex> lock(g_camCacheMutex);
        auto it = g_vanillaFovByBeh.find(behObj);
        if (it == g_vanillaFovByBeh.end()) {
            // Keep cache bounded across race reloads
            if (g_vanillaFovByBeh.size() > 256) {
                g_vanillaFovByBeh.clear();
            }
            g_vanillaFovByBeh[behObj] = vanilla;
        } else {
            vanilla = it->second;
        }
    }

    const auto& cfg = GetSettings();
    const bool overrideActive = (cfg.enabled && cfg.cameraFovDeg[slot] > 0.0f);
    const int32_t targetDeg = overrideActive
                                  ? static_cast<int32_t>(std::lround(cfg.cameraFovDeg[slot]))
                                  : vanilla.midDeg;
    const VanillaFovTriple desired = overrideActive
                                         ? VanillaFovTriple{targetDeg, targetDeg, targetDeg}
                                         : vanilla;

    if (activeCam != lastCamPtr || slot != lastSlot) {
        float outFovRad = 0.0f, frustW = 0.0f, frustH = 0.0f;
        SafeReadFloat(behObj + kOffBehOutFovRad, &outFovRad);
        SafeReadFloat(activeCam + kOffCamOutFrustW, &frustW);
        SafeReadFloat(activeCam + kOffCamOutFrustH, &frustH);
        LogInfo("[Camera] Active: \"%s\" (slot=%s) deg=(%d/%d/%d) vanilla=(%d/%d/%d) desired=(%d/%d/%d) liveOut=%.1f deg outFrust=(%.4f, %.4f)",
                camName,
                kCameraSlots[slot].iniKey,
                curMin, curMid, curMax,
                vanilla.minDeg, vanilla.midDeg, vanilla.maxDeg,
                desired.minDeg, desired.midDeg, desired.maxDeg,
                outFovRad * kRadToDeg,
                frustW,
                frustH);
        lastCamPtr = activeCam;
        lastSlot = slot;
        lastWrittenDeg = -1;
    }

    if (curMin != desired.minDeg || curMax != desired.maxDeg || curMid != desired.midDeg) {
        SafeWriteInt32(behObj + kOffBehFovMinDeg, desired.minDeg);
        SafeWriteInt32(behObj + kOffBehFovMaxDeg, desired.maxDeg);
        SafeWriteInt32(behObj + kOffBehFovMidDeg, desired.midDeg);
        SafeWriteFloat(behObj + kOffBehFovRad, static_cast<float>(desired.midDeg) * kDegToRad);

        if (lastWrittenDeg != desired.midDeg) {
            lastWrittenDeg = desired.midDeg;
            if (cfg.logVerbose) {
                LogInfo("[Camera] Applied %s base FOV -> %d/%d/%d deg (@ behObj=0x%llX)",
                        kCameraSlots[slot].iniKey,
                        desired.minDeg, desired.midDeg, desired.maxDeg,
                        static_cast<unsigned long long>(behObj));
            }
        }
    }
}

void WorkerLoop(uintptr_t exeBase) {
    LogInfo("Hotkeys: F6=Toggle Mod | F7/F8=Active Camera FOV -5/+5 | F9=Reload INI");

    uintptr_t lastCamPtr = 0;
    int lastSlot = -1;
    int32_t lastWrittenDeg = -1;

    bool prevToggle = false;
    bool prevDec = false;
    bool prevInc = false;
    bool prevReload = false;

    while (!g_stopFlag.load(std::memory_order_relaxed)) {
        auto& cfg = GetSettings();

        if (WasKeyPressedEdge(cfg.keyReloadConfig, prevReload)) {
            LogInfo("[Hotkey] Reloading INI...");
            LoadSettingsFromIni();
            lastWrittenDeg = -1;
            FeedbackBeep(660, 60);
        }

        if (WasKeyPressedEdge(cfg.keyToggleMod, prevToggle)) {
            cfg.enabled = !cfg.enabled;
            LogInfo("[Hotkey] Mod %s", cfg.enabled ? "ENABLED" : "DISABLED");
            lastWrittenDeg = -1;
            FeedbackBeep(cfg.enabled ? 990 : 440, 60);
        }

        int curSlot = g_lastActiveSlot.load(std::memory_order_relaxed);
        bool decPressed = WasKeyPressedEdge(cfg.keyDecreaseFov, prevDec);
        bool incPressed = WasKeyPressedEdge(cfg.keyIncreaseFov, prevInc);
        if ((decPressed || incPressed) && curSlot >= 0 && curSlot < CAM_COUNT) {
            float baseDeg = (cfg.cameraFovDeg[curSlot] > 0.0f)
                                ? cfg.cameraFovDeg[curSlot]
                                : kCameraSlots[curSlot].sliderDefaultDeg;
            float nextDeg = std::clamp(
                baseDeg + (incPressed ? kFovStepDeg : -kFovStepDeg),
                kFovMinDeg,
                kFovMaxDeg
            );
            cfg.cameraFovDeg[curSlot] = nextDeg;
            cfg.enabled = true;
            SaveCameraFovToIni(curSlot, nextDeg);
            LogInfo("[Hotkey] %s FOV -> %.0f deg", kCameraSlots[curSlot].iniKey, nextDeg);
            FeedbackBeep(1040, 40);
        }

        ApplyActiveCameraFov(exeBase, lastCamPtr, lastSlot, lastWrittenDeg);

        Sleep(static_cast<DWORD>(cfg.pollIntervalMs));
    }

    LogInfo("=== gridlegends-enhanced worker stopped ===");
    ShutdownLogger();
}

} // namespace

void NotifyCameraFovChanged(int slot, float newDeg) {
    if (slot < 0 || slot >= CAM_COUNT) return;
    auto& cfg = GetSettings();
    cfg.cameraFovDeg[slot] = (newDeg <= 0.0f) ? 0.0f : std::clamp(newDeg, kFovMinDeg, kFovMaxDeg);
    SaveCameraFovToIni(slot, cfg.cameraFovDeg[slot]);
}

void RestoreAllCamerasToVanilla() {
    auto& cfg = GetSettings();
    for (int i = 0; i < CAM_COUNT; ++i) {
        cfg.cameraFovDeg[i] = 0.0f;
    }
    SaveAllCameraFovsToIni();
    LogInfo("[Camera] Restored all 7 camera FOV overrides to vanilla defaults.");
}

void StartModWorker(HMODULE selfModule) {
    static std::once_flag s_startOnce;
    std::call_once(s_startOnce, [selfModule]() {
        g_selfModule = selfModule;
        g_stopFlag.store(false, std::memory_order_relaxed);

        // Initialize logger, INI settings, and all Denuvo-safe .srdata hooks synchronously
        // right after D3D12CreateDevice succeeds so BootFlow hooks are always in place
        // before the first intro screen is created.
        InitLogger(GetGameDirectory() + L"\\gridlegends_enhanced.log");
        LogInfo("=== gridlegends-enhanced initialized ===");

        uintptr_t exeBase = reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
        LogInfo("GridLegends.exe base=0x%llX", static_cast<unsigned long long>(exeBase));

        LoadSettingsFromIni();
        InstallSkipIntroHooks(exeBase);
        InstallGameplayFovMenuHooks(exeBase);
        InstallVideoOptionsMenuHooks(exeBase);

        g_workerThread = std::thread(WorkerLoop, exeBase);
    });
}

void StopModWorker() {
    g_stopFlag.store(true, std::memory_order_relaxed);
    if (g_workerThread.joinable()) {
        g_workerThread.join();
    }
}

} // namespace glmod
