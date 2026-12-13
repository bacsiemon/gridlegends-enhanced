#pragma once

#include "config/settings.h"

#include <cstdint>

namespace glmod {

// Updates the active minimap type & auto-rotate mode read by Hook_HudMinimapControl_Update.
void SetMinimapBehaviorConfig(HudMinimapType type, bool autoRotate);

// Clones HudMinimapControl's primary vtable (0x1414C6F60, 25 slots) once and swaps slot 14
// (Update, 0x3A2CD0) on this instance. Safe to call repeatedly; Denuvo-safe (zero .text edits).
bool InstallMinimapBehaviorHook(uintptr_t exeBase, void* minimapCtrl);

// Returns true if vtablePtr is either the hooked HudMinimapControl vtable or our clone.
bool IsHookedMinimapControlVTable(const void* vtablePtr);

// Returns the live Full View half-span in world meters (0 if not yet computed).
float GetMinimapFullViewHalfSpanMeters();

// Resets cached tight-UV bounds and Full View half-span when a HUD screen is destroyed.
void ResetMinimapBehaviorRuntimeState();

} // namespace glmod
