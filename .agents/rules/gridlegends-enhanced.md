---
trigger: always_on
---

# Repository Rules for `gridlegends-enhanced`

1. **Reuse maps & research notes first**:
   - Read [PATCHING_GUIDE.md](../PATCHING_GUIDE.md), [MEMORY_MAP.md](../../docs/MEMORY_MAP.md), [RESEARCH_NOTES.md](../../docs/RESEARCH_NOTES.md), and [game_rvas.h](../../dll/core/game_rvas.h) before re-investigating engine structures, RVAs, or hook strategies.
   - All features live in the native 64-bit C++17 proxy DLL (`dll/<domain>/*.cpp` + `dll/core/d3d12_thunks.asm` + `dll/core/d3d12.def` + `CMakeLists.txt`), built incrementally via CMake + Ninja (`py build_dll.py --stage`).
   - Keep `dll/core/game_rvas.h` as the **single source of truth** for all `GridLegends.exe` RVAs (`inline constexpr uintptr_t kRva*`). Reuse existing entries there rather than re-declaring `kRva*` constants or raw RVA hex literals in `.cpp` files; keep class/struct member offsets (`kOff*`) and vtable slot indices local to each `.cpp`.
2. **Denuvo-safe runtime architecture**:
   - Never modify `GridLegends.exe` on disk.
   - Never perform `LoadLibrary`, heavy I/O, or game-memory scanning inside `DllMain` (loader lock + Denuvo has not unpacked yet). Initialize lazily after `D3D12CreateDevice` succeeds.
   - Avoid inline-patching `GridLegends.exe` `.text`/code pages. Prefer data-memory/pointer operations (protected with SEH) and D3D12 COM vtable/wrapper hooks.
3. **Safe deploy workflow**:
   - Use `py build_dll.py --stage` to build and verify PE32+ exports (`@99..@117`) offline.
   - Use `py build_dll.py --apply` only when `GridLegends.exe` is not running, and `--restore` to cleanly uninstall.
4. **Keep documentation in sync**:
   - Update `dll/core/game_rvas.h`, `README.md` (end-user-friendly), and `docs/MEMORY_MAP.md` / `docs/RESEARCH_NOTES.md` whenever adding features, INI keys, hotkeys, or verified RVAs/pointer chains.
5. **Tooling & shell hygiene (avoid `exit 1` churn)**:
   - Workspace root may be the parent folder (`d:\Games\Mods\GRID Legends mod`); invoke tools with `py gridlegends-enhanced/tools/safe_disasm.py ...` (or `cd gridlegends-enhanced` first). Both `safe_disasm.py` and `inspect_assets.py` resolve `.cache/` relative to their own script path.
   - Prefer built-in offline CLI subcommands (`tools/safe_disasm.py` for binary/cache analysis and `tools/inspect_assets.py` for `.erp` / Wwise XML) over ad-hoc inline scripts.
   - When a custom Python snippet is needed in PowerShell (`pwsh`), **never** use `py -c "..."` with escaped quotes or Python 3.11 f-string backslashes — pipe a single-quoted here-string instead: `@' ... '@ | py -`.
6. **Git hygiene**:
   - Only create git commits when explicitly requested by the user.
   - Never commit compiled outputs, game binaries, logs, crash dumps, or release folders (`dll/build/`, `releases/`, `.cache/`, `*.dll`, `*.log`).

## Repository Layout
- `CMakeLists.txt` & `build_dll.py`: x64 MSVC + MASM + Ninja build, PE32+ export verifier, and deployment CLI.
- `dll/core/`: `d3d12.dll` proxy (`d3d12_proxy.cpp`, `d3d12_thunks.asm`, `d3d12.def`), thread-safe file logger (`logger.cpp`), and centralized `GridLegends.exe` RVA registry (`game_rvas.h`).
- `dll/config/`: `.ini` configuration schema and persistence (`settings.h`, `settings_io.cpp`).
- `dll/camera/`: Per-camera FOV runtime controller (`fov_controller.h`, `fov_controller.cpp`).
- `dll/menus/`: Native UI hooks (`gameplay_fov_menu.*`, `video_options_menu.*`, `intro_skip.*`).
- `tools/`: Shared baseline exe metadata (`common.py`), cached offline x64 disassembler/analyzer (`safe_disasm.py`, backed by `.cache/gridlegends_cache.sqlite` + `.pdata` bounds), and offline `.erp`/Wwise asset inspector (`inspect_assets.py`).
- `docs/` & `.agents/`: Technical memory map, research notes, and AI rules/playbook.
