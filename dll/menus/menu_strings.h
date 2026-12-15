#pragma once

#include "config/settings.h"

#include <array>

namespace glmod::menu_text {

// ----------------------------------------------------------------------------
// Shared UI Labels & Navigation
// ----------------------------------------------------------------------------
inline constexpr std::array<const char*, 2> kOffOnLabels = {{
    "Off",
    "On",
}};

inline constexpr const char* kBackToGameplayLabel = "< Back (Gameplay)";
inline constexpr const char* kBackToGameplayInfo  = "Return to Gameplay options.";

inline constexpr const char* kBackToOsdLabel      = "< Back (On-Screen Display)";
inline constexpr const char* kBackToOsdInfo       = "Return to On-Screen Display options.";

inline constexpr const char* kResetToDefaultLabel = "Reset to Default";
inline constexpr const char* kResetToDefaultInfo  = "Reset this HUD element to defaults.";

// ----------------------------------------------------------------------------
// Options -> Gameplay (Tab 0)
// ----------------------------------------------------------------------------
inline constexpr const char* kFieldOfViewLabel = "Field of View";
inline constexpr const char* kFieldOfViewInfo  =
    "Configure individual Field of View angles for each driving camera.";

inline constexpr const char* kPauseWhileUnfocusedLabel = "Pause While Unfocused";
inline constexpr const char* kPauseWhileUnfocusedInfo  =
    "Automatically pause the race when the game window loses focus.";

inline constexpr const char* kAutosaveSettingsLabel = "Autosave Settings";
inline constexpr const char* kAutosaveSettingsInfo  =
    "Automatically apply and save non-graphics settings (Gameplay, Audio, Controls) when exiting without confirmation.";

inline constexpr const char* kCollisionFixLabel = "AI Vehicle Collision Fix";
inline constexpr const char* kCollisionFixInfo  =
    "Reduces AI collision and recovery advantages against the player.\n"
    "- Fair: Equalizes collision assist, removes AI anti-slide grip and player-target bias, and adds post-impact reaction limits while keeping vanilla AI pace.\n"
    "- Raw Physics: Removes collision assist, AI barge, aggression, assists, and power/catchup boosts, and runs AI at 960 Hz physics.\n"
    "- Custom: Uses [CollisionFix] overrides in gridlegends_enhanced.ini.";

inline constexpr std::array<const char*, COLLISION_FIX_PRESET_COUNT> kCollisionFixPresetLabels = {{
    "Off",
    "Fair",
    "Raw Physics",
    "Custom",
}};

// ----------------------------------------------------------------------------
// Options -> Gameplay -> Field of View
// ----------------------------------------------------------------------------
inline constexpr std::array<const char*, CAM_COUNT> kCameraFallbackLabels = {{
    "Bumper",
    "Bonnet",
    "Dash",
    "Pillar",
    "Cockpit",
    "Near Chase",
    "Far Chase",
}};

inline constexpr std::array<const char*, CAM_COUNT> kCameraInfoTexts = {{
    "Controls the Field of View angle for the Bumper camera.",
    "Controls the Field of View angle for the Bonnet camera.",
    "Controls the Field of View angle for the Dash camera.",
    "Controls the Field of View angle for the Pillar camera.",
    "Controls the Field of View angle for the Cockpit camera.",
    "Controls the Field of View angle for the Near Chase camera.",
    "Controls the Field of View angle for the Far Chase camera.",
}};

// ----------------------------------------------------------------------------
// Options -> Gameplay -> On-Screen Display (Tab 2)
// ----------------------------------------------------------------------------
inline constexpr const char* kOsdVisibilityLabel = "Visibility"; // Renamed vanilla "Full"

// HUD Motion
inline constexpr const char* kHudMotionLabel = "HUD Motion";
inline constexpr const char* kHudMotionInfo  = "Configure HUD movement effects while driving";

inline constexpr std::array<const char*, HUD_MOTION_COUNT> kHudMotionSlotLabels = {{
    "2D Horizontal",
    "2D Vertical",
    "3D Motion",
    "Speed Zoom Out",
}};

inline constexpr std::array<const char*, HUD_MOTION_COUNT> kHudMotionSlotInfoTexts = {{
    "Horizontal cornering sway of the HUD.",
    "Vertical bump and braking dip of the HUD.",
    "Acceleration and braking depth kick of the HUD.",
    "Gradual HUD zoom-out at high speed.",
}};

// Must fit inline EngineUiString SSO buffer (<16 chars incl. NUL) for AddSmartScreenBoolToggle
inline constexpr char kHudMotionRollLabel[] = "Rotation";
inline constexpr const char* kHudMotionRollInfo =
    "Rotate HUD smoothly with camera bank angle.";

// HUD Curve
inline constexpr const char* kHudCurveLabel = "HUD Curve";
inline constexpr const char* kHudCurveInfo  =
    "Apply a curved visor or 3D angled cockpit effect to the in-race HUD.";

inline constexpr std::array<const char*, HUD_CURVE_COUNT> kHudCurveModeLabels = {{
    "Off",
    "Spherical",
    "Visor",
    "Angled",
}};

inline constexpr const char* kHudCurveStrengthLabel = "Curve Strength";
inline constexpr const char* kHudCurveStrengthInfo  =
    "Adjust the intensity of the HUD curve effect (0% to 100%).";

// Global HUD Layout Controls
inline constexpr const char* kHudLayoutEnabledLabel = "Custom HUD Positions";
inline constexpr const char* kHudLayoutEnabledInfo  =
    "Enable custom HUD anchors, positions, and scales.";

inline constexpr const char* kHudGlobalScaleLabel = "Global HUD Scale";
inline constexpr const char* kHudGlobalScaleInfo  =
    "Scale all HUD elements uniformly (50% to 150%).";

inline constexpr const char* kHudSafeZoneWidthLabel = "Safe Zone Width";
inline constexpr const char* kHudSafeZoneWidthInfo  =
    "Inset horizontal HUD edges (50% to 100%).";

inline constexpr const char* kHudSafeZoneHeightLabel = "Safe Zone Height";
inline constexpr const char* kHudSafeZoneHeightInfo  =
    "Inset vertical HUD edges (70% to 100%).";

inline constexpr const char* kHudPreventOverlapLabel = "Prevent Overlap";
inline constexpr const char* kHudPreventOverlapInfo  =
    "Keep HUD elements from overlapping automatically.";

inline constexpr const char* kHudPreviewLabel = "Preview";
inline constexpr const char* kHudPreviewInfo  =
    "Choose live HUD preview mode (boxes or actual HUD).";

inline constexpr std::array<const char*, HUD_PREVIEW_COUNT> kHudPreviewModeLabels = {{
    "Panel (Boxes)",
    "Panel (Actual HUD)",
    "Full-Screen (Boxes)",
    "Full-Screen (Actual HUD)",
    "Both (Boxes)",
    "Both (Actual HUD)",
    "Off",
}};

// ----------------------------------------------------------------------------
// Per-Element HUD Submenus & Preview Box Tags
// ----------------------------------------------------------------------------
inline constexpr std::array<const char*, HUD_ELEM_COUNT> kHudElementLabels = {{
    "Speedometer",
    "Mini Map",
    "Race Positions",
    "Timing",
    "Proximity",
    "Flashback Counter",
    "Teammate Controls",
    "Drift Score",
    "Objectives",
    "Racecraft Feed",
    "Banked Racecraft",
    "Messages",
    "Teammate Info",
}};

inline constexpr std::array<const char*, HUD_ELEM_COUNT> kHudElementShortTags = {{
    "SPD",
    "MAP",
    "POS",
    "TIME",
    "PROX",
    "FB",
    "TEAM",
    "DRIFT",
    "OBJ",
    "RC",
    "BANK",
    "MSG",
    "TMI",
}};

inline constexpr const char* kHudElemInfoMinimap      =
    "Configure visibility, position, scale, type, rotation, background, radius, and icons.";
inline constexpr const char* kHudElemInfoProximity    =
    "Configure visibility and scale.";
inline constexpr const char* kHudElemInfoTeammateInfo =
    "Configure placement, position, alignment, and scale.";
inline constexpr const char* kHudElemInfoNoToggle     =
    "Configure position, alignment, and scale.";
inline constexpr const char* kHudElemInfoDefault      =
    "Configure visibility, position, and scale.";

inline constexpr const char* kHudAnchorLabel = "Anchor";
inline constexpr const char* kHudAnchorInfo  = "Screen anchor for this HUD element.";

inline constexpr std::array<const char*, HUD_ANCHOR_COUNT> kHudAnchorLabels = {{
    "Top Left",
    "Top Center",
    "Top Right",
    "Center Left",
    "Center Right",
    "Bottom Left",
    "Bottom Center",
    "Bottom Right",
}};

inline constexpr const char* kHudAlignLabel       = "Alignment";
inline constexpr const char* kHudAlignInfo        = "Layout alignment (Auto follows anchor).";
inline constexpr const char* kHudTimingAlignInfo  = "Timing layout alignment (Auto follows anchor).";

inline constexpr std::array<const char*, 4> kHudAlignComboLabels = {{
    "Auto",
    "Left",
    "Center",
    "Right",
}};

inline constexpr std::array<const char*, 5> kHudTimingAlignComboLabels = {{
    "Auto",
    "Left",
    "Center (Space)",
    "Center (Line)",
    "Right",
}};

inline constexpr std::array<const char*, HUD_ALIGN_COUNT> kHudContentAlignLabels = {{
    "Auto",
    "Left",
    "Center",
    "Right",
    "Center (Line)",
}};

inline constexpr const char* kHudMirrorLabel = "Mirror";
inline constexpr const char* kHudMirrorInfo  =
    "Flip icon side (Auto mirrors on right anchors).";

inline constexpr std::array<const char*, HUD_MIRROR_COUNT> kHudMirrorModeLabels = {{
    "Auto",
    "Off",
    "On",
}};

inline constexpr const char* kHudTeammateInfoLabel = "Teammate Info";
inline constexpr const char* kHudTeammateInfoInfo  =
    "Choose where the teammate status bar is shown.";

inline constexpr std::array<const char*, HUD_TEAMMATE_MODE_COUNT> kHudTeammateInfoModeLabels = {{
    "Below D-pad Controls",
    "Under Race Positions",
    "Floating",
    "Off",
}};

inline constexpr const char* kHudDriverIconLabel = "Driver Icon";
inline constexpr const char* kHudDriverIconInfo  =
    "Choose where driver badges appear on each standings row.";

inline constexpr std::array<const char*, HUD_DRIVER_ICON_COUNT> kHudDriverIconModeLabels = {{
    "Default",
    "Hanging",
    "Before Name",
    "After Name",
    "After Gap",
}};

inline constexpr const char* kHudPosXLabel      = "Position X";
inline constexpr const char* kHudPosXInfo       = "Horizontal offset from anchor.";

inline constexpr const char* kHudPosYLabel      = "Position Y";
inline constexpr const char* kHudPosYInfo       = "Vertical offset from anchor.";

inline constexpr const char* kHudElemScaleLabel = "Element Scale";
inline constexpr const char* kHudElemScaleInfo  = "Scale this HUD element (50% to 150%).";

// Minimap Submenu Controls
inline constexpr const char* kHudMinimapTypeLabel = "Minimap Type";
inline constexpr const char* kHudMinimapTypeInfo  = "Choose minimap shape and view mode.";

inline constexpr std::array<const char*, HUD_MINIMAP_TYPE_COUNT> kHudMinimapTypeLabels = {{
    "Default",
    "Circle Expanded",
    "Square",
    "Full View (Gran Turismo)",
}};

inline constexpr const char* kHudMinimapAutoRotateLabel = "Auto Rotate";
inline constexpr const char* kHudMinimapAutoRotateInfo  =
    "Rotate the minimap with your car heading. Turn off for a fixed map.";

inline constexpr const char* kHudMinimapBgOpacityLabel = "Background Opacity";
inline constexpr const char* kHudMinimapBgOpacityInfo  =
    "Opacity of the minimap background (0% to 100%).";

inline constexpr const char* kHudMinimapRadiusLabel = "Radius";
inline constexpr const char* kHudMinimapRadiusInfo  =
    "Minimap view range (100% to 500%).";

inline constexpr const char* kHudMinimapIconSizeLabel = "Icon Size";
inline constexpr const char* kHudMinimapIconSizeInfo  =
    "Scale minimap car and track icons (25% to 200%).";

inline constexpr const char* kHudMinimapIconAutoScaleLabel = "Auto-Scale Icons";
inline constexpr const char* kHudMinimapIconAutoScaleInfo  =
    "Scale minimap icons automatically with minimap radius and Full View zoom.";

// ----------------------------------------------------------------------------
// Options -> Video -> Basic (Tab 0)
// ----------------------------------------------------------------------------
// Must fit inline EngineUiString SSO buffer (<16 chars incl. NUL) for AddSmartScreenBoolToggle
inline constexpr char kSkipIntroLabel[] = "Skip Intro";

} // namespace glmod::menu_text
