#pragma once

#include <cstdint>

namespace glmod {

// Initialize RVAs and internal vtables for native Options Combo UI
// (Switch + Label for true boolean rows, native floating dropdown for all other
// multi-option rows, and arrow-free sliders).
bool InitOptionsComboUi(uintptr_t exeBase);

// Called by a hooked SmartScreen right before SmartScreen::Instantiate runs.
// Wraps widgetType == 2 factories in tabs [firstTab .. tabCount-1] so each
// created BaseComboExtendedControl is automatically upgraded.
// Pass firstTab = 1 when Tab 0 is already spied on by another hook (e.g. gameplay_fov_menu)
// which forwards Tab 0 combo widgets via OnOptionsComboWidgetCreated().
void WrapSmartScreenComboTabs(void* screen, void* smartScreenConfig, int firstTab);

// Called when a SmartScreen begins populating (resets active dropdown state for this screen).
void ResetOptionsComboUiForScreen(void* screen);

// Registers the active OptionsVideoScreen* so ComboIndexControl<uint32_t> rows
// (Display Device, Resolution, Graphics Preset, and all 20 Video Advanced rows)
// can resolve their option labels read-only from OptionsVideoScreen's native tables.
void RegisterVideoOptionsScreen(void* videoScreen);

// Register a newly created widgetType == 2 combo control (BaseComboExtendedControl*).
// Safe to call on any widget; non-combo or unsupported controls are ignored cleanly.
void OnOptionsComboWidgetCreated(void* screen, void* widget, void* rowElem);

// Call from a screen's OnBack hook BEFORE other back handlers.
// Returns true if an open floating dropdown was closed and the Back action was consumed.
bool HandleOptionsComboBackPressed(void* screen);

// Force-close any open floating dropdown (e.g. when entering FOV sub-menu or closing screen).
void CloseOptionsComboDropdown(void* screen);

// True while a floating combo dropdown is currently open.
bool IsOptionsComboDropdownOpen();

} // namespace glmod
