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

## Discovering Runtime FOV Addresses (Built-In Scanner)
1. Deploy `d3d12.dll` (`py build_dll.py --apply`) and launch GRID Legends into a Practice Session.
2. Open Camera/Display settings, set the in-game FOV slider to **65**, apply, and press **`F10`**.
3. Change the in-game FOV slider to **55**, apply, and press **`F10`**.
4. Repeat for **75** (`F10`) and **85** (`F10`). (Press **`F11`** anytime to reset back to step 1.)
5. Check `gridlegends_enhanced.log`:
   - Once narrowed to `<= 8` candidates, the scanner logs static vs. heap status, neighboring float values (`-0x10..+0x10`), and 1-level static pointers inside `GridLegends.exe`.
   - Once narrowed to `1` candidate, it automatically binds the live address so **`F7`/`F8`** immediately test FOV changes in-game.
6. Record the verified RVA / pointer chain in `docs/MEMORY_MAP.md` and `gridlegends_enhanced.ini` (`[Pointer]`).

## x64 Proxy & Denuvo Pitfalls
- **Never link `d3d12.lib`**: Our output DLL *is* `d3d12.dll`. Load `System32\d3d12.dll` dynamically via `GetSystemDirectoryW` + `LoadLibraryW`.
- **MASM thunk stack alignment**: Any call to C++ from an x64 `.asm` thunk must keep `RSP % 16 == 0` with 32 bytes of shadow space, preserve `rcx/rdx/r8/r9` and `xmm0..xmm3`, and restore exact entry `RSP` before `jmp rax` so stack arguments (5th+ params) remain untouched.
- **SEH-only leaf helpers**: Under `/EHsc`, keep `__try`/`__except` in small POD leaf functions with no C++ objects requiring unwinding.
- **No `FreeLibrary` / thread join on process exit**: In `DllMain(DLL_PROCESS_DETACH)`, only stop threads or call `FreeLibrary` when `lpvReserved == nullptr` (explicit unload); during process termination (`lpvReserved != nullptr`), exit immediately to avoid deadlocks.
