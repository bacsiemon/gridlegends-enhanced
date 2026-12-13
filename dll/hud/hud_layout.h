#pragma once

#include "config/settings.h"

#include <array>
#include <cstdint>

namespace glmod {

struct HudRect {
    float x = 0.0f;
    float y = 0.0f;
    float w = 0.0f;
    float h = 0.0f;
};

struct HudSafeZone {
    float left = 0.0f;
    float top = 0.0f;
    float right = 177.7778f;
    float bottom = 100.0f;
    float width = 177.7778f;
    float height = 100.0f;
    bool isInset = false;
};

struct HudSolvedSlot {
    bool active = false;
    float effectiveScale = 1.0f;
    HudRect requested{};
    HudRect resolved{};
    bool wasPushed = false;
    bool isOverlapping = false;
};

struct HudSolvedLayout {
    float aspectRatio = 16.0f / 9.0f;
    float virtW = 177.7778f;
    float virtH = 100.0f;
    HudSafeZone safeZone{};
    std::array<HudSolvedSlot, HUD_ELEM_COUNT> slots{};
};

enum HudEditAxis : int {
    HUD_EDIT_AXIS_BOTH = 0,
    HUD_EDIT_AXIS_X = 1,
    HUD_EDIT_AXIS_Y = 2
};

// Initialize HUD layout runtime with GridLegends.exe base address.
void InitHudLayout(uintptr_t exeBase);

// Notify runtime HUD screens that GetSettings().hudLayout changed (lock-free revision bump).
// Pass editedSlot >= 0 while scrubbing a specific element so other elements remain locked.
void NotifyHudLayoutChanged(int editedSlot = -1, HudEditAxis editedAxis = HUD_EDIT_AXIS_BOTH);

// Query live viewport aspect ratio (e.g. 1.7778 on 16:9, 2.37 on 21:9).
float GetHudViewportAspectRatio();

// Effective combined scale for a slot (clamped to [0.35, 2.00]).
float ComputeHudEffectiveScale(const HudLayoutSettings& cfg, int slot);

// Effective minimap icon scale (Icon Size % * optional 1/sqrt(radiusFactor) auto-scale).
float ComputeHudMinimapIconScale(const HudLayoutSettings& cfg);

// Anchor reference helpers (in vertical-aspect units on the safe-zone perimeter).
void GetHudAnchorScreenPoint(HudAnchor anchor, const HudSafeZone& sz, float* outAx, float* outAy);
void GetHudAnchorElementPivot(HudAnchor anchor, float* outPx, float* outPy);

// Valid slider bounds [minX..maxX] and [minY..maxY] for the given slot, anchor, scale, safe zone, and aspect ratio.
void GetHudElementSliderBounds(const HudLayoutSettings& cfg, int slot, float aspectRatio,
                               float* outMinX, float* outMaxX, float* outMinY, float* outMaxY);

// Solve requested & overlap-resolved rects for all 13 slots.
// If includeDriftOnly is false, DriftScore is marked inactive (e.g., non-Drift race).
HudSolvedLayout SolveHudLayout(const HudLayoutSettings& cfg,
                               float aspectRatio,
                               bool includeDriftOnly = true,
                               int editedSlot = -1,
                               HudEditAxis editedAxis = HUD_EDIT_AXIS_BOTH,
                               bool speedoHasBoost = false,
                               bool speedoHasDlc3 = false);

// Live HUD state queries for slider bounds & OSD preview when paused in-race.
bool IsActiveHudSpeedoBoost();
bool IsActiveHudDlc3();

// Shared Speedometer inner-node normalization margins (used by runtime layout and OSD preview).
void GetSpeedoNormMargins(bool boostActive, bool dlc3Active,
                          float* rpmMT, float* rpmMB, float* rpmML, float* rpmMR,
                          float* dlcMT, float* dlcMB, float* dlcML, float* dlcMR);

// Called from hud_motion.cpp inside the shared 11 HUD screen vtable hooks.
bool IsHudLayoutRuntimeActive();
void UpdateHudLayoutForScreen(void* screen, void* visCtrl, const char* factoryName);
void OnHudScreenDestroyedForLayout(void* screen);

} // namespace glmod
