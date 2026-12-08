---
trigger: always_on
---

# Repository Rules for `gridlegends-enhanced`

1. **Reuse maps & research notes first**:
   - Read [PATCHING_GUIDE.md](../PATCHING_GUIDE.md), [MEMORY_MAP.md](../../docs/MEMORY_MAP.md), and [RESEARCH_NOTES.md](../../docs/RESEARCH_NOTES.md) before re-investigating engine structures or hook strategies.
   - All features live in the native 64-bit C++17 proxy DLL (`dll/<domain>/*.cpp` + `dll/core/d3d12_thunks.asm` + `dll/core/d3d12.def` + `CMakeLists.txt`), built incrementally via CMake + Ninja (`py build_dll.py --stage`).
2. **Denuvo-safe runtime architecture**:
   - Never modify `GridLegends.exe` on disk.
   - Never perform `LoadLibrary`, heavy I/O, or game-memory scanning inside `DllMain` (loader lock + Denuvo has not unpacked yet). Initialize lazily after `D3D12CreateDevice` succeeds.
   - Avoid inline-patching `GridLegends.exe` `.text`/code pages. Prefer data-memory/pointer operations (protected with SEH) and D3D12 COM vtable/wrapper hooks.
3. **Safe deploy workflow**:
   - Use `py build_dll.py --stage` to build and verify PE32+ exports (`@99..@117`) offline.
   - Use `py build_dll.py --apply` only when `GridLegends.exe` is not running, and `--restore` to cleanly uninstall.
4. **Keep documentation in sync**:
   - Update `README.md` (end-user-friendly) and `docs/MEMORY_MAP.md` / `docs/RESEARCH_NOTES.md` whenever adding features, INI keys, hotkeys, or verified RVAs/pointer chains.
5. **Git hygiene**:
   - Only create git commits when explicitly requested by the user.
   - Never commit compiled outputs, game binaries, logs, crash dumps, or release folders (`dll/build/`, `releases/`, `.cache/`, `*.dll`, `*.log`).

## Repository Layout
- `CMakeLists.txt` & `build_dll.py`: x64 MSVC + MASM + Ninja build, PE32+ export verifier, and deployment CLI.
- `dll/core/`: `d3d12.dll` proxy (`d3d12_proxy.cpp`, `d3d12_thunks.asm`, `d3d12.def`) and thread-safe file logger (`logger.cpp`).
- `dll/config/`: `.ini` configuration schema and persistence (`settings.h`, `settings_io.cpp`).
- `dll/camera/`: Per-camera FOV runtime controller (`fov_controller.h`, `fov_controller.cpp`).
- `dll/menus/`: Native `Options → Gameplay → Field of View` sub-menu injector (`gameplay_fov_menu.h`, `gameplay_fov_menu.cpp`).
- `tools/`: Shared baseline exe metadata (`common.py`) and cached offline x64 disassembler/analyzer (`safe_disasm.py`, backed by `.cache/gridlegends_cache.sqlite`).
- `docs/` & `.agents/`: Technical memory map, research notes, and AI rules/playbook.
