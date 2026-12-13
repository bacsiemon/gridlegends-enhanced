#pragma once

#include <cstdint>

namespace glmod {

// Installs Denuvo-safe writable .srdata hooks on OptionsGameplayScreen so
// Options -> Gameplay replaces the vanilla Driver Head FOV slider with a
// native "Field of View" sub-menu (7 per-camera sliders, 30-120 step 5)
// and injects HUD Motion & customizable HUD Layout submenus into Tab 2 (On-Screen Display).
bool InstallGameplayFovMenuHooks(uintptr_t exeBase);

// Lightweight per-frame check called from OptionsComboUi::Update to hide/restore
// the HUD Layout preview automatically when switching tabs or resizing the window.
void OnGameplayOptionsTick(void* screen);

} // namespace glmod
