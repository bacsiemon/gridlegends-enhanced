#pragma once

#define WIN32_LEAN_AND_MEAN
#include <windows.h>

namespace glmod {

void StartModWorker(HMODULE selfModule);
void StopModWorker();

// Called by the Options -> Gameplay UI when a camera FOV slider changes or resets.
void NotifyCameraFovChanged(int slot, float newDeg);
void RestoreAllCamerasToVanilla();

} // namespace glmod
