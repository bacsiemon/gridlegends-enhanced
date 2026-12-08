# GRID Legends Runtime Modding Playbook (x64 / D3D12 / Denuvo)

## Fast Workflow
1. **Check existing maps first**: Read `docs/MEMORY_MAP.md` and `docs/RESEARCH_NOTES.md`.
2. **Build & verify exports offline**:
   ```powershell
   py build_dll.py --stage
   ```
3. **Deploy to game folder** (close `GridLegends.exe` first):
   ```powershell
   py build_dll.py --apply
   py build_dll.py --verify
   ```
4. **Inspect runtime logs**: Read `D:\Games\Legit Games\GridLegends\gridlegends_enhanced.log` after testing in-game.
5. **Uninstall cleanly**:
   ```powershell
   py build_dll.py --restore
   ```

## Runtime Architecture Notes
- **Native UI Injection (`dll/menus/gameplay_fov_menu.cpp`):** Hooks writable `.srdata` `CmuiFunc` vtables (`InfoPanelFn`, `OnBack`, `OnApply`, `OnRestoreDefaults`) and sets their MSVC static init guards to `0x80000001`. Replaces the vanilla Driver Head FOV row in Tab 0 (`Options → Gameplay`) with a native **`Field of View`** sub-menu button and appends `< Back (Gameplay)` + 7 native per-camera sliders (`30–120`, step `5`).
- **Live Camera FOV (`dll/camera/fov_controller.cpp`):** Resolves `[[[exe + 0x24051B0] + 0xE0] + 0x1E0] + 0x20` (`CarCameraBehaviour`) and updates its integer degree fields (`+0x24` min, `+0x28` max, `+0x2C` mid) for player driving cameras (`car_0!general$Cam*`, excluding `CamRep*`/`FETrans*`).
- **Live-Readable Logs (`dll/core/logger.cpp`):** Opens `gridlegends_enhanced.log` via `_wfsopen(..., L"wt", _SH_DENYNO)` so logs can be read while `GridLegends.exe` is running.

## x64 Proxy & Denuvo Pitfalls
- **Never link `d3d12.lib`**: Our output DLL *is* `d3d12.dll`. Load `System32\d3d12.dll` dynamically via `GetSystemDirectoryW` + `LoadLibraryW`.
- **MASM thunk stack alignment**: Any call to C++ from an x64 `.asm` thunk must keep `RSP % 16 == 0` with 32 bytes of shadow space, preserve `rcx/rdx/r8/r9` and `xmm0..xmm3`, and restore exact entry `RSP` before `jmp rax` so stack arguments (5th+ params) remain untouched.
- **SEH-only leaf helpers**: Under `/EHsc`, keep `__try`/`__except` in small POD leaf functions with no C++ objects requiring unwinding.
- **No `FreeLibrary` / thread join on process exit**: In `DllMain(DLL_PROCESS_DETACH)`, only stop threads or call `FreeLibrary` when `lpvReserved == nullptr` (explicit unload); during process termination (`lpvReserved != nullptr`), exit immediately to avoid deadlocks.
