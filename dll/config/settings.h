#pragma once

#include <array>
#include <cstdint>
#include <string>

namespace glmod {

enum CameraSlot : int {
    CAM_BUMPER = 0,
    CAM_BONNET = 1,
    CAM_DASH = 2,
    CAM_PILLAR = 3,
    CAM_COCKPIT = 4,
    CAM_CHASE_NEAR = 5,
    CAM_CHASE_FAR = 6,
    CAM_COUNT = 7
};

struct CameraSlotInfo {
    const char* iniKey;
    const char* lngKey;
    const char* fallbackLabel;
    float vanillaDefaultDeg;
    float sliderDefaultDeg;
};

inline constexpr std::array<CameraSlotInfo, CAM_COUNT> kCameraSlots = {{
    {"Bumper",    "lng_bumper_camera",    "Bumper",     80.0f, 80.0f},
    {"Bonnet",    "lng_bonnet_camera",    "Bonnet",     80.0f, 80.0f},
    {"Dash",      "lng_dash_camera",      "Dash",       80.0f, 80.0f},
    {"Pillar",    "lng_pillar_camera",    "Pillar",     80.0f, 80.0f},
    {"Cockpit",   "lng_cockpit_camera",   "Cockpit",    75.0f, 75.0f},
    {"NearChase", "lng_nearchase_camera", "Near Chase", 80.0f, 80.0f},
    {"FarChase",  "lng_farchase_camera",  "Far Chase",  80.0f, 80.0f},
}};

inline constexpr float kFovMinDeg = 30.0f;
inline constexpr float kFovMaxDeg = 120.0f;
inline constexpr float kFovStepDeg = 5.0f;

struct ModSettings {
    // [General]
    bool enabled = true;
    bool skipIntro = false;
    bool logVerbose = true;
    bool audioFeedback = false;
    int pollIntervalMs = 8;

    // [CameraFOV] per-camera FOV in degrees (0.0 = vanilla default untouched; otherwise 30..120)
    std::array<float, CAM_COUNT> cameraFovDeg = {0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f};

    // [Hotkeys] Win32 Virtual-Key codes (optional quick live tweaks)
    int keyToggleMod = 0x75;      // F6
    int keyDecreaseFov = 0x76;    // F7 (-5 deg on active camera)
    int keyIncreaseFov = 0x77;    // F8 (+5 deg on active camera)
    int keyReloadConfig = 0x78;   // F9
};

ModSettings& GetSettings();
std::wstring GetGameDirectory();
std::wstring GetIniFilePath();

bool LoadSettingsFromIni();
bool WriteDefaultIniIfMissing();
bool SaveCameraFovToIni(int slot, float deg);
bool SaveAllCameraFovsToIni();
bool SaveSkipIntroToIni(bool skipIntro);

} // namespace glmod
