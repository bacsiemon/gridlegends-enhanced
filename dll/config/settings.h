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

enum HudCurveMode : uint8_t {
    HUD_CURVE_OFF       = 0,
    HUD_CURVE_SPHERICAL = 1,
    HUD_CURVE_VISOR     = 2,
    HUD_CURVE_ANGLED    = 3,
    HUD_CURVE_COUNT     = 4
};

inline constexpr float kHudCurveStrengthMin = 0.0f;
inline constexpr float kHudCurveStrengthMax = 100.0f;
inline constexpr float kHudCurveStrengthStep = 5.0f;
inline constexpr float kHudCurveStrengthDefault = 50.0f;

inline constexpr std::array<HudMotionSlotInfo, HUD_MOTION_COUNT> kHudMotionSlots = {{
    {"Motion2DHorizontal", "2D Horizontal",  "Horizontal cornering sway of the HUD.", kHudMotionDefault},
    {"Motion2DVertical",   "2D Vertical",    "Vertical bump and braking dip of the HUD.", kHudMotionDefault},
    {"Motion3D",           "3D Motion",      "Acceleration and braking depth kick of the HUD.", kHudMotionDefault},
    {"SpeedZoomOut",       "Speed Zoom Out", "Gradual HUD zoom-out at high speed.", kHudMotionDefault},
}};

enum HudAnchor : uint8_t {
    HUD_ANCHOR_TOP_LEFT = 0,
    HUD_ANCHOR_TOP_CENTER = 1,
    HUD_ANCHOR_TOP_RIGHT = 2,
    HUD_ANCHOR_CENTER_LEFT = 3,
    HUD_ANCHOR_CENTER_RIGHT = 4,
    HUD_ANCHOR_BOTTOM_LEFT = 5,
    HUD_ANCHOR_BOTTOM_CENTER = 6,
    HUD_ANCHOR_BOTTOM_RIGHT = 7,
    HUD_ANCHOR_COUNT = 8
};

struct HudOptionInfo {
    const char* iniName;
    const char* label;
};

inline constexpr std::array<HudOptionInfo, HUD_ANCHOR_COUNT> kHudAnchors = {{
    {"TopLeft",      "Top Left"},
    {"TopCenter",    "Top Center"},
    {"TopRight",     "Top Right"},
    {"CenterLeft",   "Center Left"},
    {"CenterRight",  "Center Right"},
    {"BottomLeft",   "Bottom Left"},
    {"BottomCenter", "Bottom Center"},
    {"BottomRight",  "Bottom Right"},
}};

inline constexpr std::array<HudOptionInfo, HUD_CURVE_COUNT> kHudCurveModes = {{
    {"Off",       "Off"},
    {"Spherical", "Spherical"},
    {"Visor",     "Visor"},
    {"Angled",    "Angled"},
}};

enum HudContentAlign : uint8_t {
    HUD_ALIGN_AUTO = 0,
    HUD_ALIGN_LEFT = 1,
    HUD_ALIGN_CENTER = 2,       // For Timing: Center (Space)
    HUD_ALIGN_RIGHT = 3,
    HUD_ALIGN_CENTER_LINE = 4,  // For Timing: Center (Line)
    HUD_ALIGN_COUNT = 5
};

inline constexpr std::array<HudOptionInfo, HUD_ALIGN_COUNT> kHudContentAligns = {{
    {"Auto",       "Auto"},
    {"Left",       "Left"},
    {"Center",     "Center"},
    {"Right",      "Right"},
    {"CenterLine", "Center (Line)"},
}};

enum HudMirrorMode : uint8_t {
    HUD_MIRROR_AUTO = 0,
    HUD_MIRROR_OFF  = 1,
    HUD_MIRROR_ON   = 2,
    HUD_MIRROR_COUNT = 3
};

inline constexpr std::array<HudOptionInfo, HUD_MIRROR_COUNT> kHudMirrorModes = {{
    {"Auto", "Auto"},
    {"Off",  "Off"},
    {"On",   "On"},
}};

enum HudTeammateInfoMode : uint8_t {
    HUD_TEAMMATE_BELOW_CONTROLS = 0,
    HUD_TEAMMATE_UNDER_RACE_POSITIONS = 1,
    HUD_TEAMMATE_FLOATING = 2,
    HUD_TEAMMATE_OFF = 3,
    HUD_TEAMMATE_MODE_COUNT = 4
};

inline constexpr std::array<HudOptionInfo, HUD_TEAMMATE_MODE_COUNT> kHudTeammateInfoModes = {{
    {"BelowControls",      "Below D-pad Controls"},
    {"UnderRacePositions", "Under Race Positions"},
    {"Floating",           "Floating"},
    {"Off",                "Off"},
}};

enum HudDriverIconMode : uint8_t {
    HUD_DRIVER_ICON_DEFAULT     = 0, // Reserved 40px icon gutter inside box
    HUD_DRIVER_ICON_HANGING     = 1, // Icon hangs outside box margin (0px outer padding, screen-edge clamped)
    HUD_DRIVER_ICON_BEFORE_NAME = 2, // Icon inside row between '|' and driver name (0px outer padding)
    HUD_DRIVER_ICON_AFTER_NAME  = 3, // Icon inside row right after driver name, before gap (0px outer padding)
    HUD_DRIVER_ICON_AFTER_GAP   = 4, // Icon at end of row after time gap / result (0px outer padding)
    HUD_DRIVER_ICON_COUNT       = 5
};

inline constexpr std::array<HudOptionInfo, HUD_DRIVER_ICON_COUNT> kHudDriverIconModes = {{
    {"Default",    "Default"},
    {"Hanging",    "Hanging"},
    {"BeforeName", "Before Name"},
    {"AfterName",  "After Name"},
    {"AfterGap",   "After Gap"},
}};

inline constexpr bool HudDriverIconIsInsideRow(HudDriverIconMode mode) {
    return mode == HUD_DRIVER_ICON_BEFORE_NAME ||
           mode == HUD_DRIVER_ICON_AFTER_NAME ||
           mode == HUD_DRIVER_ICON_AFTER_GAP;
}

enum HudSlotAlignKind : uint8_t {
    HUD_ALIGN_KIND_NONE   = 0,  // Speedometer, MiniMap, Proximity, DriftScore
    HUD_ALIGN_KIND_ALIGN  = 1,  // RacePositions, Objectives, TeammateControls, TeammateInfo, Racecraft
    HUD_ALIGN_KIND_TIMING = 2,  // Timing (Auto, Left, Center (Space), Center (Line), Right)
    HUD_ALIGN_KIND_MIRROR = 3,  // Messages, BankedRacecraft, FlashbackCounter
};

// Resolves per-element content alignment to cmui_kernel UIElement::hAlign (0=left, 1=centre, 2=right)
inline constexpr uint8_t ResolveHudContentHAlign(HudContentAlign align, HudAnchor anchor) {
    switch (align) {
        case HUD_ALIGN_LEFT:        return 0u;
        case HUD_ALIGN_CENTER:
        case HUD_ALIGN_CENTER_LINE: return 1u;
        case HUD_ALIGN_RIGHT:       return 2u;
        case HUD_ALIGN_AUTO:
        default:
            switch (anchor) {
                case HUD_ANCHOR_TOP_CENTER:
                case HUD_ANCHOR_BOTTOM_CENTER:
                    return 1u;
                case HUD_ANCHOR_TOP_RIGHT:
                case HUD_ANCHOR_CENTER_RIGHT:
                case HUD_ANCHOR_BOTTOM_RIGHT:
                    return 2u;
                default:
                    return 0u;
            }
    }
}

inline constexpr bool ResolveHudMirror(HudMirrorMode mode, HudAnchor anchor) {
    switch (mode) {
        case HUD_MIRROR_OFF: return false;
        case HUD_MIRROR_ON:  return true;
        case HUD_MIRROR_AUTO:
        default:
            return anchor == HUD_ANCHOR_TOP_RIGHT ||
                   anchor == HUD_ANCHOR_CENTER_RIGHT ||
                   anchor == HUD_ANCHOR_BOTTOM_RIGHT;
    }
}

enum HudPreviewMode : uint8_t {
    HUD_PREVIEW_PANEL_BOXES = 0,
    HUD_PREVIEW_PANEL_ACTUAL = 1,
    HUD_PREVIEW_FULLSCREEN_BOXES = 2,
    HUD_PREVIEW_FULLSCREEN_ACTUAL = 3,
    HUD_PREVIEW_BOTH_BOXES = 4,
    HUD_PREVIEW_BOTH_ACTUAL = 5,
    HUD_PREVIEW_OFF = 6,
    HUD_PREVIEW_COUNT = 7
};

inline constexpr bool HudPreviewShowsPanel(HudPreviewMode m) {
    return m == HUD_PREVIEW_PANEL_BOXES || m == HUD_PREVIEW_PANEL_ACTUAL ||
           m == HUD_PREVIEW_BOTH_BOXES  || m == HUD_PREVIEW_BOTH_ACTUAL;
}

inline constexpr bool HudPreviewShowsFullscreen(HudPreviewMode m) {
    return m == HUD_PREVIEW_FULLSCREEN_BOXES || m == HUD_PREVIEW_FULLSCREEN_ACTUAL ||
           m == HUD_PREVIEW_BOTH_BOXES       || m == HUD_PREVIEW_BOTH_ACTUAL;
}

inline constexpr bool HudPreviewUsesActualHud(HudPreviewMode m) {
    return m == HUD_PREVIEW_PANEL_ACTUAL ||
           m == HUD_PREVIEW_FULLSCREEN_ACTUAL ||
           m == HUD_PREVIEW_BOTH_ACTUAL;
}

inline constexpr std::array<HudOptionInfo, HUD_PREVIEW_COUNT> kHudPreviewModes = {{
    {"Panel",            "Panel (Boxes)"},
    {"PanelActual",      "Panel (Actual HUD)"},
    {"FullScreen",       "Full-Screen (Boxes)"},
    {"FullScreenActual", "Full-Screen (Actual HUD)"},
    {"Both",             "Both (Boxes)"},
    {"BothActual",       "Both (Actual HUD)"},
    {"Off",              "Off"},
}};

enum HudElementSlot : uint8_t {
    HUD_ELEM_SPEEDOMETER = 0,
    HUD_ELEM_MINIMAP = 1,
    HUD_ELEM_RACE_POSITIONS = 2,
    HUD_ELEM_TIMING = 3,
    HUD_ELEM_PROXIMITY = 4,
    HUD_ELEM_FLASHBACK_COUNTER = 5,
    HUD_ELEM_TEAMMATE_CONTROLS = 6,
    HUD_ELEM_DRIFT_SCORE = 7,
    HUD_ELEM_OBJECTIVES = 8,
    HUD_ELEM_RACECRAFT = 9,
    HUD_ELEM_BANKED_RACECRAFT = 10,
    HUD_ELEM_MESSAGES = 11,
    HUD_ELEM_TEAMMATE_INFO = 12,
    HUD_ELEM_COUNT = 13
};

struct HudElementSlotInfo {
    const char* iniKey;
    const char* label;
    const char* shortTag;
    HudAnchor defaultAnchor;
    float defaultX;      // Vertical-aspect units (100 = screen height)
    float defaultY;      // Vertical-aspect units (100 = screen height)
    float nominalW;      // Unscaled fallback width in 1080p UI px
    float nominalH;      // Unscaled fallback height in 1080p UI px
    float contentOffX;   // Optional visual sub-rect X inside full-screen wrapper (1080p UI px)
    float contentOffY;   // Optional visual sub-rect Y inside full-screen wrapper (1080p UI px)
    bool isDriftOnly;    // Skipped from overlap checks in non-Drift modes
};

inline constexpr std::array<HudElementSlotInfo, HUD_ELEM_COUNT> kHudElementSlots = {{
    {"Speedometer",      "Speedometer",       "SPD",   HUD_ANCHOR_BOTTOM_RIGHT, 10.0f,  6.5f, 270.0f, 252.0f,   0.0f,   0.0f, false},
    {"MiniMap",          "Mini Map",          "MAP",   HUD_ANCHOR_BOTTOM_LEFT,   8.0f, 18.5f, 256.0f, 256.0f,   0.0f,   0.0f, false},
    {"RacePositions",    "Race Positions",    "POS",   HUD_ANCHOR_TOP_LEFT,      6.5f,  9.0f, 380.0f, 256.0f, -40.0f,   0.0f, false},
    {"Timing",           "Timing",            "TIME",  HUD_ANCHOR_TOP_RIGHT,    10.5f,  9.0f, 350.0f, 202.0f,   0.0f,   0.0f, false},
    {"Proximity",        "Proximity",         "PROX",  HUD_ANCHOR_TOP_CENTER,    0.0f,  5.0f, 260.0f,  60.0f,   0.0f,   0.0f, false},
    {"FlashbackCounter", "Flashback Counter", "FB",    HUD_ANCHOR_BOTTOM_LEFT,  10.0f,  9.5f,  80.0f,  32.0f,   0.0f,   0.0f, false},
    {"TeammateControls", "Teammate Controls", "TEAM",  HUD_ANCHOR_BOTTOM_LEFT,  34.0f,  9.5f, 300.0f, 184.0f,   0.0f,   0.0f, false},
    {"DriftScore",       "Drift Score",       "DRIFT", HUD_ANCHOR_TOP_CENTER,    0.0f, 13.0f, 320.0f, 222.0f, 800.0f, 140.0f, true },
    {"Objectives",       "Objectives",        "OBJ",   HUD_ANCHOR_CENTER_LEFT,  10.0f, -7.5f, 320.0f, 152.0f,   0.0f,   0.0f, false},
    {"Racecraft",        "Racecraft Feed",    "RC",    HUD_ANCHOR_TOP_CENTER,    0.0f, 12.0f, 280.0f,  92.0f,   0.0f,   0.0f, false},
    {"BankedRacecraft",  "Banked Racecraft",  "BANK",  HUD_ANCHOR_TOP_RIGHT,    10.5f, 33.0f, 120.0f,  36.0f,   0.0f,   0.0f, false},
    {"Messages",         "Messages",          "MSG",   HUD_ANCHOR_TOP_CENTER,    0.0f, 24.0f, 480.0f,  60.0f,   0.0f,   0.0f, false},
    {"TeammateInfo",     "Teammate Info",     "TMI",   HUD_ANCHOR_BOTTOM_LEFT,  34.0f,  9.5f, 300.0f,  36.0f,   0.0f,   0.0f, false},
}};

inline constexpr float kHudScaleMinPct          = 50.0f;
inline constexpr float kHudScaleMaxPct          = 150.0f;
inline constexpr float kHudScaleStepPct         = 5.0f;
inline constexpr float kHudScaleDefaultPct      = 100.0f;
inline constexpr float kHudEffectiveScaleMin    = 0.35f;
inline constexpr float kHudEffectiveScaleMax    = 2.00f;
inline constexpr float kHudSafeZoneWidthMinPct  = 50.0f;
inline constexpr float kHudSafeZoneHeightMinPct = 70.0f;
inline constexpr float kHudSafeZoneMaxPct       = 100.0f;
inline constexpr float kHudSafeZoneStepPct      = 5.0f;
inline constexpr float kHudSafeZoneDefaultPct   = 100.0f;
inline constexpr float kHudMinimapRadiusMinPct      = 100.0f;
inline constexpr float kHudMinimapRadiusMaxPct      = 500.0f;
inline constexpr float kHudMinimapRadiusStepPct     = 25.0f;
inline constexpr float kHudMinimapRadiusDefaultPct  = 100.0f;
inline constexpr float kHudMinimapIconSizeMinPct    = 25.0f;
inline constexpr float kHudMinimapIconSizeMaxPct    = 200.0f;
inline constexpr float kHudMinimapIconSizeStepPct   = 5.0f;
inline constexpr float kHudMinimapIconSizeDefaultPct = 100.0f;
inline constexpr bool  kHudMinimapIconAutoScaleDefault = false;
inline constexpr float kHudMinimapIconScaleMin      = 0.20f;
inline constexpr float kHudMinimapIconScaleMax      = 2.50f;

enum HudMinimapType : uint8_t {
    HUD_MINIMAP_TYPE_DEFAULT         = 0,
    HUD_MINIMAP_TYPE_CIRCLE_EXPANDED = 1,
    HUD_MINIMAP_TYPE_SQUARE          = 2,
    HUD_MINIMAP_TYPE_FULL_VIEW       = 3,
    HUD_MINIMAP_TYPE_COUNT           = 4
};

inline constexpr std::array<HudOptionInfo, HUD_MINIMAP_TYPE_COUNT> kHudMinimapTypes = {{
    {"Default",        "Default"},
    {"CircleExpanded", "Circle Expanded"},
    {"Square",         "Square"},
    {"FullView",       "Full View (Gran Turismo)"},
}};

inline constexpr HudMinimapType kHudMinimapTypeDefault       = HUD_MINIMAP_TYPE_DEFAULT;
inline constexpr bool           kHudMinimapAutoRotateDefault = true;
inline constexpr float          kHudMinimapBgOpacityMinPct   = 0.0f;
inline constexpr float          kHudMinimapBgOpacityMaxPct   = 100.0f;
inline constexpr float          kHudMinimapBgOpacityStepPct  = 5.0f;
inline constexpr float          kHudMinimapBgOpacityDefaultPct = 20.0f;

inline constexpr float kHudPosStepUnits             = 0.5f;
inline constexpr float kHudOverlapGapUnits      = 1.0f;

inline constexpr HudSlotAlignKind GetHudSlotAlignKind(int slot) {
    switch (slot) {
        case HUD_ELEM_RACE_POSITIONS:
        case HUD_ELEM_OBJECTIVES:
        case HUD_ELEM_TEAMMATE_CONTROLS:
        case HUD_ELEM_TEAMMATE_INFO:
        case HUD_ELEM_RACECRAFT:
            return HUD_ALIGN_KIND_ALIGN;
        case HUD_ELEM_TIMING:
            return HUD_ALIGN_KIND_TIMING;
        case HUD_ELEM_MESSAGES:
        case HUD_ELEM_BANKED_RACECRAFT:
        case HUD_ELEM_FLASHBACK_COUNTER:
            return HUD_ALIGN_KIND_MIRROR;
        default:
            return HUD_ALIGN_KIND_NONE;
    }
}

struct HudElementLayout {
    bool customized = false;
    HudAnchor anchor = HUD_ANCHOR_TOP_LEFT;
    float x = 0.0f;
    float y = 0.0f;
    float scalePct = kHudScaleDefaultPct;
    HudContentAlign align = HUD_ALIGN_AUTO;
    HudMirrorMode mirror = HUD_MIRROR_AUTO;
};

struct HudLayoutSettings {
    bool enabled = false;
    float globalScalePct = kHudScaleDefaultPct;
    float safeZoneWidthPct = kHudSafeZoneDefaultPct;
    float safeZoneHeightPct = kHudSafeZoneDefaultPct;
    float minimapRadiusPct = kHudMinimapRadiusDefaultPct;
    float minimapIconSizePct = kHudMinimapIconSizeDefaultPct;
    bool minimapIconAutoScale = kHudMinimapIconAutoScaleDefault;
    HudMinimapType minimapType = kHudMinimapTypeDefault;
    bool minimapAutoRotate = kHudMinimapAutoRotateDefault;
    float minimapBgOpacityPct = kHudMinimapBgOpacityDefaultPct;
    bool preventOverlap = true;
    HudPreviewMode previewMode = HUD_PREVIEW_PANEL_BOXES;
    HudTeammateInfoMode teammateInfoMode = HUD_TEAMMATE_BELOW_CONTROLS;
    HudDriverIconMode driverIconMode = HUD_DRIVER_ICON_DEFAULT;
    std::array<HudElementLayout, HUD_ELEM_COUNT> elements{};

    HudLayoutSettings() {
        ResetToDefaults();
    }

    void ResetElementToDefault(int slot) {
        if (slot < 0 || slot >= HUD_ELEM_COUNT) return;
        const auto& info = kHudElementSlots[slot];
        elements[slot].customized = false;
        elements[slot].anchor = info.defaultAnchor;
        elements[slot].x = info.defaultX;
        elements[slot].y = info.defaultY;
        elements[slot].scalePct = kHudScaleDefaultPct;
        elements[slot].align = HUD_ALIGN_AUTO;
        elements[slot].mirror = HUD_MIRROR_AUTO;
        if (slot == HUD_ELEM_MINIMAP) {
            minimapRadiusPct = kHudMinimapRadiusDefaultPct;
            minimapIconSizePct = kHudMinimapIconSizeDefaultPct;
            minimapIconAutoScale = kHudMinimapIconAutoScaleDefault;
            minimapType = kHudMinimapTypeDefault;
            minimapAutoRotate = kHudMinimapAutoRotateDefault;
            minimapBgOpacityPct = kHudMinimapBgOpacityDefaultPct;
        }
    }

    void ResetToDefaults() {
        enabled = false;
        globalScalePct = kHudScaleDefaultPct;
        safeZoneWidthPct = kHudSafeZoneDefaultPct;
        safeZoneHeightPct = kHudSafeZoneDefaultPct;
        minimapRadiusPct = kHudMinimapRadiusDefaultPct;
        minimapIconSizePct = kHudMinimapIconSizeDefaultPct;
        minimapIconAutoScale = kHudMinimapIconAutoScaleDefault;
        minimapType = kHudMinimapTypeDefault;
        minimapAutoRotate = kHudMinimapAutoRotateDefault;
        minimapBgOpacityPct = kHudMinimapBgOpacityDefaultPct;
        preventOverlap = true;
        previewMode = HUD_PREVIEW_PANEL_BOXES;
        teammateInfoMode = HUD_TEAMMATE_BELOW_CONTROLS;
        driverIconMode = HUD_DRIVER_ICON_DEFAULT;
        for (int i = 0; i < HUD_ELEM_COUNT; ++i) {
            ResetElementToDefault(i);
        }
    }
};

inline constexpr bool HudSlotIsActiveInLayout(int slot, const HudLayoutSettings& cfg) {
    if (slot == HUD_ELEM_PROXIMITY) {
        return false;
    }
    if (slot == HUD_ELEM_TEAMMATE_INFO) {
        return cfg.teammateInfoMode == HUD_TEAMMATE_FLOATING;
    }
    return slot >= 0 && slot < HUD_ELEM_COUNT;
}

inline void HudSlotEffectiveNominalBox(
    int slot,
    const HudLayoutSettings& cfg,
    float* outW,
    float* outH,
    float* outContentOffX = nullptr,
    float* outContentOffY = nullptr,
    bool speedoHasBoost = false,
    bool speedoHasDlc3 = false)
{
    if (slot < 0 || slot >= HUD_ELEM_COUNT) return;
    const auto& info = kHudElementSlots[slot];
    float w = info.nominalW;
    float h = info.nominalH;
    float ox = info.contentOffX;
    float oy = info.contentOffY;
    const HudDriverIconMode iconMode = cfg.enabled ? cfg.driverIconMode : HUD_DRIVER_ICON_DEFAULT;
    const HudTeammateInfoMode tmMode = cfg.enabled ? cfg.teammateInfoMode : HUD_TEAMMATE_BELOW_CONTROLS;
    if (slot == HUD_ELEM_SPEEDOMETER) {
        if (speedoHasBoost) {
            w = 334.0f;
            h = speedoHasDlc3 ? 319.0f : 312.0f;
        } else if (speedoHasDlc3) {
            w = 304.0f;
            h = 306.0f;
        }
    } else if (slot == HUD_ELEM_TEAMMATE_CONTROLS && tmMode != HUD_TEAMMATE_BELOW_CONTROLS) {
        w = 220.0f;
        h = 140.0f;
        ox = 0.0f;
    } else if (slot == HUD_ELEM_RACE_POSITIONS) {
        if (iconMode != HUD_DRIVER_ICON_DEFAULT) {
            w = 340.0f;
            ox = 0.0f;
        }
        if (tmMode == HUD_TEAMMATE_UNDER_RACE_POSITIONS) {
            h = info.nominalH + 46.0f; // +10px gap + 36px teammate bar
        }
    } else if (slot == HUD_ELEM_TEAMMATE_INFO) {
        if (iconMode != HUD_DRIVER_ICON_DEFAULT) {
            w = 260.0f;
            ox = 0.0f;
        }
    }
    if (outW) *outW = w;
    if (outH) *outH = h;
    if (outContentOffX) *outContentOffX = ox;
    if (outContentOffY) *outContentOffY = oy;
}

struct ModSettings {
    // [General]
    bool enabled = true;
    bool skipIntro = false;
    bool pauseWhileUnfocused = true;
    bool autosaveSettings = false;
    bool fixSponsorProgress = true;
    bool keepSponsorProgressOnSwitch = true;
    bool logVerbose = true;
    int pollIntervalMs = 8;

    // [CameraFOV] per-camera FOV in degrees (0.0 = vanilla default untouched; otherwise 30..120)
    std::array<float, CAM_COUNT> cameraFovDeg = {0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f};

    // [HUD] HUD motion intensities (0..100, step 5) & roll motion toggle, plus HUD curve
    std::array<float, HUD_MOTION_COUNT> hudMotion = {
        kHudMotionDefault, kHudMotionDefault, kHudMotionDefault, kHudMotionDefault
    };
    bool hudMotionRoll = kHudMotionRollDefault;
    HudCurveMode hudCurveMode = HUD_CURVE_OFF;
    float hudCurveStrengthPct = kHudCurveStrengthDefault;

    // [HUDLayout] customizable HUD element anchors, positions, and scales
    HudLayoutSettings hudLayout{};
};

ModSettings& GetSettings();
std::wstring GetGameDirectory();

bool LoadSettingsFromIni();
bool SaveCameraFovToIni(int slot, float deg);
bool SaveAllCameraFovsToIni();
bool SaveAllHudMotionToIni();
bool SaveHudCurveToIni();
bool SaveHudLayoutToIni();
bool SaveSkipIntroToIni(bool skipIntro);
bool SavePauseWhileUnfocusedToIni(bool pauseWhileUnfocused);
bool SaveAutosaveSettingsToIni(bool autosaveSettings);

} // namespace glmod
