#pragma once

#include "config/settings.h"

#include <cstddef>
#include <cstdint>

namespace glmod {

void InitHudCurve(uintptr_t exeBase);
void SyncHudCurveAtomicsFromSettings();
void NotifyHudCurveModeChanged(HudCurveMode mode);
void NotifyHudCurveStrengthChanged(float strengthPct);

void AttachHudCurveForScreen(void* screen, void* visCtrl, void* const* detachedElems, size_t detachedCount);
void DetachHudCurveForScreen(void* screen);

} // namespace glmod
