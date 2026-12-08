#pragma once

#define WIN32_LEAN_AND_MEAN
#include <windows.h>

namespace glmod {

void StartModWorker(HMODULE selfModule);
void StopModWorker();

} // namespace glmod
