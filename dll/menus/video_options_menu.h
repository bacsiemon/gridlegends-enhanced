#pragma once

#include <cstdint>

namespace glmod {

// Installs Denuvo-safe writable .srdata hooks on OptionsVideoScreen to add a native
// "Skip Intro" (Off / On) toggle to Options -> Video -> Basic.
bool InstallVideoOptionsMenuHooks(uintptr_t exeBase);

} // namespace glmod
