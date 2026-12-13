#pragma once

#include "config/settings.h"
#include "hud/hud_layout.h"

#include <cstdint>

namespace glmod {

// Initialize preview RVAs with GridLegends.exe base address.
void InitHudLayoutPreview(uintptr_t exeBase);

// Reset cached element pointers when a new OptionsGameplayScreen instance opens.
void ResetHudLayoutPreviewForScreen(void* screen);

// Update and display the live HUD layout preview (Panel / Full-Screen / Both / Off).
void UpdateHudLayoutPreview(void* screen,
                            const HudLayoutSettings& cfg,
                            int selectedSlot,
                            int editedSlot,
                            HudEditAxis editedAxis);

// Hide all preview overlays (when exiting HUD Layout sub-menu or closing Options).
void HideHudLayoutPreview();

// Returns true when freshly built/updated Actual HUD templates need a post-layout sync pass
// once cmui_kernel populates measured layoutRects (e.g., Teammate Info docked under Race Positions).
bool HudLayoutPreviewNeedsMeasuredSync();

} // namespace glmod
