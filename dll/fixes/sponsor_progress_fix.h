#pragma once

#include <cstdint>

namespace glmod {

// Installs Denuvo-safe .srdata hooks for sponsor switching and initializes
// global App -> ServiceRegistry discovery for PlayerSponsorSystem & ObjectiveSystem.
bool InstallSponsorProgressFixHooks(uintptr_t exeBase);

// Lightweight fast-path poll called from the worker loop until both
// PlayerSponsorSystem & ObjectiveSystem ISaveData hooks and SponsorObjective
// vtable hooks are attached.
void PollAttachSponsorFixSystems();

} // namespace glmod
