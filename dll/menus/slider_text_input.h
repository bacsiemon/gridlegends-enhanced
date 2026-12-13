#pragma once

#include <cstdint>

namespace glmod {

// Initialize inline numeric text input support for Options sliders.
bool InitSliderTextInput(uintptr_t exeBase);

// Restore Win32 WndProc subclass and IUIInputProvider vtable on shutdown.
void ShutdownSliderTextInput();

// Called once per constructed BaseSliderExtendedControl (from Hook_SliderTrackCbCopy).
void OnSliderConstructed(void* sliderWidget);

// True while the user is actively typing into a slider's inline numeric box.
bool IsSliderTextInputActive();

// Cancels active inline slider edit on Back/Esc and returns true if consumed.
bool HandleSliderTextInputBackPressed();

// Cancels any active inline slider edit cleanly (dropdown open, screen reset, submenu switch).
void CancelSliderTextInput();

} // namespace glmod
