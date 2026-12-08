#pragma once

#include <cstdint>

namespace glmod {

// Installs Denuvo-safe writable .srdata hooks on OptionsGameplayScreen so
// Options -> Gameplay replaces the vanilla Driver Head FOV slider with a
// native "Field of View (Camera Options)" sub-menu containing 7 per-camera
// sliders (30-120, step 5).
bool InstallGameplayFovMenuHooks(uintptr_t exeBase);

} // namespace glmod
