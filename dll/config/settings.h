#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace glmod {

struct ModSettings {
    // [General]
    bool enabled = true;
    bool logVerbose = true;
    bool audioFeedback = true;

    // [FOV]
    bool fovOverrideEnabled = false;
    float targetFovScale = 0.75f;  // 0.65 = vanilla slider 65, 1.00 = 100, etc.
    float fovStep = 0.05f;
    float minFovScale = 0.25f;
    float maxFovScale = 1.60f;
    int pollIntervalMs = 16;

    // [CameraFOV] per-camera overrides (0.0 = use vanilla / unchanged)
    float fovBumper = 0.0f;
    float fovBonnet = 0.0f;
    float fovCockpit = 0.0f;
    float fovDashboard = 0.0f;
    float fovChaseNear = 0.0f;
    float fovChaseFar = 0.0f;

    // [Pointer] optional pre-configured pointer chains (module RVA + deref offsets)
    uint64_t pointerBaseRva = 0;
    std::vector<int64_t> pointerOffsets;
    uint64_t activeCamBaseRva = 0;
    std::vector<int64_t> activeCamOffsets;

    // [Scanner] built-in runtime discovery tools
    bool scannerEnabled = true;
    std::vector<float> scannerSequence = {0.65f, 0.55f, 0.75f, 0.85f};
    float scannerTolerance = 0.0005f;

    // [Hotkeys] Win32 Virtual-Key codes
    int keyToggleMod = 0x75;      // F6
    int keyDecreaseFov = 0x76;    // F7
    int keyIncreaseFov = 0x77;    // F8
    int keyReloadConfig = 0x78;   // F9
    int keyFovScanStep = 0x79;    // F10 (Shift+F10 resets)
    int keyCamScanStep = 0x7A;    // F11 (Shift+F11 resets)
    int keyUiProbe = 0x7B;        // F12 (Options -> Gameplay memory probe)
};

ModSettings& GetSettings();
std::wstring GetGameDirectory();
std::wstring GetIniFilePath();

bool LoadSettingsFromIni();
bool WriteDefaultIniIfMissing();
bool SaveFovScaleToIni(float scale);

} // namespace glmod
