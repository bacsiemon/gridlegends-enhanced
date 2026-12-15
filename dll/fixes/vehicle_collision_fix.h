#pragma once

#include <cstdint>

namespace glmod {

/// Captures the initial .srdata collision_assistance snapshot and stores exeBase.
void InitVehicleCollisionFix(uintptr_t exeBase);

/// Throttled worker tick: hot-reloads [CollisionFix] INI overrides and applies them to .srdata.
void PollApplyVehicleCollisionFix();

} // namespace glmod
