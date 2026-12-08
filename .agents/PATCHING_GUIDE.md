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

## Discovering Runtime FOV, Camera ID, and Options UI (Built-In Probes)
1. Deploy `d3d12.dll` (`py build_dll.py --apply`) and launch GRID Legends into a Practice Session.
2. **Options → Gameplay UI Probe (`F12`):** Open **Options → Gameplay** (where `Field of View (Driver Head Camera)` is visible) and press **`F12`**. Wait for the second beep; this logs string addresses and referencing heap/vtable pointers.
3. **FOV Float Scanner (`F10`, `Shift+F10` resets):** In **Options → Gameplay**, set `Field of View (Driver Head Camera)` to **65** → apply → press **`F10`**, then **55** → **`F10`**, **75** → **`F10`**, **85** → **`F10`**. Once narrowed to 1 candidate (double rising beep), **`F7`/`F8`** immediately test live FOV changes.
4. **Active Camera ID Scanner (`F11`, `Shift+F11` resets):** Back on track, cycle to a non-default camera (**Cam A**, e.g. Bonnet) → press **`F11`**, switch to **Cam B** (e.g. Cockpit) → **`F11`**, switch to **Cam C** (e.g. Chase Near) → **`F11`**, then cycle back to **Cam A** → **`F11`**.
5. Inspect `D:\Games\Legit Games\GridLegends\gridlegends_enhanced.log` and record verified RVAs / pointer chains / UI object layouts in `docs/MEMORY_MAP.md`.

## x64 Proxy & Denuvo Pitfalls
- **Never link `d3d12.lib`**: Our output DLL *is* `d3d12.dll`. Load `System32\d3d12.dll` dynamically via `GetSystemDirectoryW` + `LoadLibraryW`.
- **MASM thunk stack alignment**: Any call to C++ from an x64 `.asm` thunk must keep `RSP % 16 == 0` with 32 bytes of shadow space, preserve `rcx/rdx/r8/r9` and `xmm0..xmm3`, and restore exact entry `RSP` before `jmp rax` so stack arguments (5th+ params) remain untouched.
- **SEH-only leaf helpers**: Under `/EHsc`, keep `__try`/`__except` in small POD leaf functions with no C++ objects requiring unwinding.
- **No `FreeLibrary` / thread join on process exit**: In `DllMain(DLL_PROCESS_DETACH)`, only stop threads or call `FreeLibrary` when `lpvReserved == nullptr` (explicit unload); during process termination (`lpvReserved != nullptr`), exit immediately to avoid deadlocks.
