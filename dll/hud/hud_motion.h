#pragma once

#include <cstdint>

namespace glmod {

// Installs Denuvo-safe writable .srdata hooks on all 11 HUD screen factories
// (Race, Drift, Time Attack, Time Trial, Cross Discipline, Elimination,
// Demolition Derby, Endurance, DLC3, and Test Drive).
bool InstallHudMotionHooks(uintptr_t exeBase);

// Updates a live HUD motion slider value (0..100) atomically for immediate in-race preview.
void NotifyHudMotionChanged(int slot, float value);

// Synchronizes live atomic HUD motion values from GetSettings().hudMotion.
void SyncHudMotionAtomicsFromSettings();

// Restores all 4 HUD motion settings to defaults (50), updates atomics, and persists to INI.
void RestoreAllHudMotionToDefaults();

} // namespace glmod
