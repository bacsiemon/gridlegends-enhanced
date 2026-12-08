#pragma once

#include <cstdint>

namespace glmod {

// Installs Denuvo-safe writable .srdata BootFlow screen factory hooks to skip
// startup logos, legal/epilepsy notices, and the initial Press Any Button splash screen
// so the game proceeds straight to login/profile load and "Connecting to online servers".
bool InstallSkipIntroHooks(uintptr_t exeBase);

} // namespace glmod
