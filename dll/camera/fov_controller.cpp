#include "camera/fov_controller.h"
#include "config/settings.h"
#include "core/logger.h"
#include "menus/gameplay_fov_menu.h"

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
constexpr uintptr_t kOffBehaviourParams = 0x020;
constexpr uintptr_t kOffBehParamsFovRad = 0x01C;

constexpr float kDegToRad = 3.14159265358979323846f / 180.0f;
constexpr float kRadToDeg = 180.0f / 3.14159265358979323846f;

std::atomic<bool> g_stopFlag{false};
std::thread g_workerThread;
HMODULE g_selfModule = nullptr;

std::mutex g_camCacheMutex;
std::unordered_map<uintptr_t, float> g_vanillaFovByCam;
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
    if (std::strcmp(cam, "CamChaseFar") == 0) return CAM_CHASE_FAR;
    if (StartsWith(cam, "CamChase")) return CAM_CHASE_NEAR;
    return -1;
}

void ApplyActiveCameraFov(uintptr_t exeBase, uintptr_t& lastCamPtr, int& lastSlot, float& lastWrittenDeg) {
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

    uintptr_t behaviour = 0;
    if (!SafeReadPtr(activeCam + kOffCamBehaviour, &behaviour) || behaviour < 0x10000) {
        return;
    }

    uintptr_t behParams = 0;
    if (!SafeReadPtr(behaviour + kOffBehaviourParams, &behParams) || behParams < 0x10000) {
        return;
    }

    float curFovRad = 0.0f;
    if (!SafeReadFloat(behParams + kOffBehParamsFovRad, &curFovRad) || curFovRad < 0.15f || curFovRad > 3.05f) {
        return;
    }

    float vanillaFovRad = curFovRad;
    {
        std::lock_guard<std::mutex> lock(g_camCacheMutex);
        auto it = g_vanillaFovByCam.find(behParams);
        if (it == g_vanillaFovByCam.end()) {
            // Keep cache bounded across race reloads
            if (g_vanillaFovByCam.size() > 256) {
                g_vanillaFovByCam.clear();
            }
            g_vanillaFovByCam[behParams] = curFovRad;
            vanillaFovRad = curFovRad;
        } else {
            vanillaFovRad = it->second;
        }
    }

    const auto& cfg = GetSettings();
    float desiredFovRad = (cfg.enabled && cfg.cameraFovDeg[slot] > 0.0f)
                              ? (cfg.cameraFovDeg[slot] * kDegToRad)
                              : vanillaFovRad;
    float desiredFovDeg = desiredFovRad * kRadToDeg;

    if (activeCam != lastCamPtr || slot != lastSlot) {
        float frustW = 0.0f, frustH = 0.0f;
        SafeReadFloat(activeCam + kOffCamOutFrustW, &frustW);
        SafeReadFloat(activeCam + kOffCamOutFrustH, &frustH);
        LogInfo("[Camera] Active: \"%s\" (slot=%s) curFov=%.1f vanilla=%.1f desired=%.1f outFrust=(%.4f, %.4f)",
                camName,
                kCameraSlots[slot].iniKey,
                curFovRad * kRadToDeg,
                vanillaFovRad * kRadToDeg,
                desiredFovDeg,
                frustW,
                frustH);
        lastCamPtr = activeCam;
        lastSlot = slot;
        lastWrittenDeg = -1.0f;
    }

    if (std::fabs(curFovRad - desiredFovRad) > 0.0005f) {
        SafeWriteFloat(behParams + kOffBehParamsFovRad, desiredFovRad);
        if (std::fabs(lastWrittenDeg - desiredFovDeg) > 0.05f) {
            lastWrittenDeg = desiredFovDeg;
            if (cfg.logVerbose) {
                LogInfo("[Camera] Applied %s FOV -> %.1f deg (%.5f rad @ behParams=0x%llX)",
                        kCameraSlots[slot].iniKey,
                        desiredFovDeg,
                        desiredFovRad,
                        static_cast<unsigned long long>(behParams));
            }
        }
    }
}

void WorkerLoop() {
    InitLogger(GetGameDirectory() + L"\\gridlegends_enhanced.log");
    LogInfo("=== gridlegends-enhanced worker started ===");

    uintptr_t exeBase = reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
    LogInfo("GridLegends.exe base=0x%llX", static_cast<unsigned long long>(exeBase));

    LoadSettingsFromIni();

    // Install Denuvo-safe .srdata hooks for Options -> Gameplay -> Field of View (Camera Options)
    InstallGameplayFovMenuHooks(exeBase);

    LogInfo("Hotkeys: F6=Toggle Mod | F7/F8=Active Camera FOV -5/+5 | F9=Reload INI");

    uintptr_t lastCamPtr = 0;
    int lastSlot = -1;
    float lastWrittenDeg = -1.0f;

    bool prevToggle = false;
    bool prevDec = false;
    bool prevInc = false;
    bool prevReload = false;

    while (!g_stopFlag.load(std::memory_order_relaxed)) {
        auto& cfg = GetSettings();

        if (WasKeyPressedEdge(cfg.keyReloadConfig, prevReload)) {
            LogInfo("[Hotkey] Reloading INI...");
            LoadSettingsFromIni();
            lastWrittenDeg = -1.0f;
            FeedbackBeep(660, 60);
        }

        if (WasKeyPressedEdge(cfg.keyToggleMod, prevToggle)) {
            cfg.enabled = !cfg.enabled;
            LogInfo("[Hotkey] Mod %s", cfg.enabled ? "ENABLED" : "DISABLED");
            lastWrittenDeg = -1.0f;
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
