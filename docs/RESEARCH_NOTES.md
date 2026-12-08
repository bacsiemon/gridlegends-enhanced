# GRID Legends Research Notes

## Engine & Asset Packaging
- **Engine:** Codemasters EGO Engine 4.0+ (64-bit, Direct3D 12).
- **Camera / Game Configs:** Unlike older EGO titles (e.g., *GRID Autosport*), loose `cameras.xml` files are not present on disk. Core databases and camera configs live inside the encrypted `game.dat` (36 MB) + `game.daf` archive.
- **UI Templates (`ui_templates.erp`):** Unencrypted `ERPK` v4 archive containing Zstandard-compressed JSON templates. `eaid://ui_package/templates/screens/frontend/main_menu_options_gameplay_screen.uitemplate` is a generic `smart_screen` shell (`button_list` `StackerElement` + `smart_panel` `NullElement`); individual option entries (such as `Field of View (Driver Head Camera)`) are populated dynamically at runtime by C++ code inside `GridLegends.exe`.
- **Per-Car `.erp` Files:** `asset_groups/vehicle_package/cars/<car>/<car>.erp` are unencrypted `ERPK` v4 archives with Zstandard (`28 B5 2F FD`) compressed resources (meshes, textures, materials, `VehicleIntView`, `WOInstances`), not global camera FOV definitions.
- **User Config:** `Documents\My Games\GRID Legends\hardwaresettings\hardware_settings_config.xml` only controls graphics, audio, mirrors, and motion/UDP telemetry; it has no FOV key.

## Proxy DLL Strategy (`d3d12.dll`)
- `GridLegends.exe` loads `d3d12.dll` from the application directory before `System32` (confirmed in practice by `CodiesVR`).
- `C:\Windows\System32\d3d12.dll` exports 19 functions (`@99` NONAME through `@117` `GetBehaviorValue`).
- All 18 non-hooked exports are forwarded via ABI-transparent x64 MASM tail-jump thunks (`dll/core/d3d12_thunks.asm`) that lazily load `System32\d3d12.dll` on first use without touching `LoadLibrary` inside `DllMain`.
- `D3D12CreateDevice` (`@101`) is wrapped in `dll/core/d3d12_proxy.cpp` to start the mod worker thread only **after** D3D12 initializes (guaranteeing Denuvo has finished unpacking).

## Denuvo Constraints & Safe Hooking Rules
1. **Never patch `GridLegends.exe` on disk** and **never `VirtualProtect` / inline-patch executable code pages inside `GridLegends.exe`** at runtime; Denuvo integrity checks will terminate the process.
2. **Data-memory reads/writes** (updating live float fields like the FOV scale via pointer chains) do not touch code pages and are safe when wrapped in SEH (`__try`/`__except`).
3. **D3D12 COM vtable / wrapper hooks** (wrapping `ID3D12Device` / `ID3D12GraphicsCommandList` / `IDXGISwapChain` returned from `D3D12CreateDevice`) live entirely outside `GridLegends.exe` code pages and provide a clean fallback/upgrade path for projection-matrix FOV scaling or an in-game overlay if the slider float is clamped or insufficient.
