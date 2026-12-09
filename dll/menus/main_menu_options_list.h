#pragma once

#include <cstdint>

namespace glmod {

// Installs Denuvo-safe .srdata hooks on FrontendTabOptionsScreen (frontend_tab_options)
// to replace the 4x2 main menu Options tile grid with a clean native vertical list.
bool InstallMainMenuOptionsListHooks(uintptr_t exeBase);

} // namespace glmod
