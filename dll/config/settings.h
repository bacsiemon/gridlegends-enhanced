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
    const char* infoText;
    float vanillaDefaultDeg;
    float sliderDefaultDeg;
};

inline constexpr std::array<CameraSlotInfo, CAM_COUNT> kCameraSlots = {{
    {"Bumper",    "lng_bumper_camera",    "Bumper",     "Controls the Field of View angle for the Bumper camera.",     80.0f, 80.0f},
    {"Bonnet",    "lng_bonnet_camera",    "Bonnet",     "Controls the Field of View angle for the Bonnet camera.",     80.0f, 80.0f},
    {"Dash",      "lng_dash_camera",      "Dash",       "Controls the Field of View angle for the Dash camera.",       80.0f, 80.0f},
    {"Pillar",    "lng_pillar_camera",    "Pillar",     "Controls the Field of View angle for the Pillar camera.",     80.0f, 80.0f},
    {"Cockpit",   "lng_cockpit_camera",   "Cockpit",    "Controls the Field of View angle for the Cockpit camera.",    75.0f, 75.0f},
    {"NearChase", "lng_nearchase_camera", "Near Chase", "Controls the Field of View angle for the Near Chase camera.", 80.0f, 80.0f},
    {"FarChase",  "lng_farchase_camera",  "Far Chase",  "Controls the Field of View angle for the Far Chase camera.",  80.0f, 80.0f},
}};

inline constexpr float kFovMinDeg = 30.0f;
inline constexpr float kFovMaxDeg = 120.0f;
inline constexpr float kFovStepDeg = 5.0f;

enum HudMotionSlot : int {
    HUD_MOTION_2D_HORIZONTAL = 0,
    HUD_MOTION_2D_VERTICAL = 1,
    HUD_MOTION_3D = 2,
    HUD_MOTION_SPEED_ZOOM = 3,
    HUD_MOTION_COUNT = 4
};

struct HudMotionSlotInfo {
    const char* iniKey;
    const char* label;
    const char* infoText;
    float defaultVal;
};

inline constexpr float kHudMotionMin = 0.0f;
inline constexpr float kHudMotionMax = 100.0f;
inline constexpr float kHudMotionStep = 5.0f;
inline constexpr float kHudMotionDefault = 50.0f;
inline constexpr bool  kHudMotionRollDefault = true;

inline constexpr std::array<HudMotionSlotInfo, HUD_MOTION_COUNT> kHudMotionSlots = {{
    {"Motion2DHorizontal", "2D Horizontal",  "Controls horizontal lateral cornering sway of the HUD.", kHudMotionDefault},
    {"Motion2DVertical",   "2D Vertical",    "Controls vertical kerb, bump, and braking dip motion of the HUD.", kHudMotionDefault},
    {"Motion3D",           "3D Motion",      "Controls outwards/inwards acceleration and braking scale depth kick of the HUD.", kHudMotionDefault},
    {"SpeedZoomOut",       "Speed Zoom Out", "Controls gradual GRID 2 style speed-based HUD zoom-out at high speed.", kHudMotionDefault},
}};

struct ModSettings {
    // [General]
    bool enabled = true;
    bool skipIntro = false;
    bool fixSponsorProgress = true;
    bool keepSponsorProgressOnSwitch = true;
    bool logVerbose = true;
    int pollIntervalMs = 8;

    // [CameraFOV] per-camera FOV in degrees (0.0 = vanilla default untouched; otherwise 30..120)
    std::array<float, CAM_COUNT> cameraFovDeg = {0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f};

    // [HUD] HUD motion intensities (0..100, step 5) & roll motion toggle
    std::array<float, HUD_MOTION_COUNT> hudMotion = {
        kHudMotionDefault, kHudMotionDefault, kHudMotionDefault, kHudMotionDefault
    };
    bool hudMotionRoll = kHudMotionRollDefault;
};

ModSettings& GetSettings();
std::wstring GetGameDirectory();
std::wstring GetIniFilePath();

bool LoadSettingsFromIni();
bool WriteDefaultIniIfMissing();
bool SaveCameraFovToIni(int slot, float deg);
bool SaveAllCameraFovsToIni();
bool SaveHudMotionToIni(int slot, float val);
bool SaveAllHudMotionToIni();
bool SaveSkipIntroToIni(bool skipIntro);

} // namespace glmod
