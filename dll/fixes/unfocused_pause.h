#pragma once

#include <cstdint>

namespace glmod {

/// Initializes unfocused auto-pause control and attempts to attach the SystemEventManager hook.
void InitUnfocusedPauseControl(uintptr_t exeBase);

/// Polls for the live SystemEventManager singleton and installs the heap vtable hook once ready.
void PollAttachUnfocusedPauseHook();

/// Updates the live pause-while-unfocused toggle state (takes effect immediately mid-race).
void NotifyPauseWhileUnfocusedChanged(bool pauseWhileUnfocused);

} // namespace glmod
