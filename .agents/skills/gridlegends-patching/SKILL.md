---
name: gridlegends-patching
description: >-
  Follows the established workflow, memory map, cached offline disassembly tools,
  and Denuvo-safe build/verification pipeline when debugging, extending, or creating
  runtime hooks for GRID Legends inside gridlegends-enhanced.
---

# GRID Legends Runtime Patching Workflow

Follow this checklist whenever creating or modifying features inside this repository:

1. **Consult pre-verified maps first (skip redundant discovery)**:
   - Read [MEMORY_MAP.md](../../../docs/MEMORY_MAP.md), [RESEARCH_NOTES.md](../../../docs/RESEARCH_NOTES.md), and [game_rvas.h](../../../dll/core/game_rvas.h) before scanning memory, re-disassembling known functions, or adding new RVAs.
   - Follow [PATCHING_GUIDE.md](../../PATCHING_GUIDE.md) for x64 proxy, Denuvo, SEH, and `.srdata` hooking rules.
2. **Use the cached offline analysis tools (no need to run the game once snapshotted)**:
   - Note: Commands may run from the parent workspace folder; either `cd gridlegends-enhanced` first or call `py gridlegends-enhanced/tools/...` directly (both tools resolve paths relative to `__file__`).
   - Because `GridLegends.exe` `.udata` is Denuvo-encrypted on disk, snapshot the unpacked `.udata`/`.rdata`/`.srdata` sections **once** while the game is running (this also imports all ~71k exact x64 `.pdata` `RUNTIME_FUNCTION` bounds from disk):
     ```powershell
     py tools/safe_disasm.py --snapshot
     ```
   - Afterward, run all disassembly, function resolution, caller/xref/pointer scans, struct/vtable dumps, and SQL queries **100% offline**:
     ```powershell
     py tools/safe_disasm.py --status
     py tools/safe_disasm.py --func 0x140DD5A60 --max-lines 80
     py tools/safe_disasm.py 0x608000 +0x200
     py tools/safe_disasm.py -s 0x140DF3B20 -e 0x140DF3BC0
     py tools/safe_disasm.py --callers 0x140EC8990 --limit 30
     py tools/safe_disasm.py --strings lng_bumper_camera
     py tools/safe_disasm.py --xrefs 0x141A763D0
     py tools/safe_disasm.py --ptr-xrefs 0x1404E3D80
     py tools/safe_disasm.py --vtable 0x1418489F8 --count 28
     py tools/safe_disasm.py --qwords 0x141A8D6B8 --count 20
     py tools/safe_disasm.py --hexdump 0x141A8D6B8 --size 0x80
     py tools/safe_disasm.py --sql "SELECT * FROM funcs WHERE start_va >= 0x140608000 LIMIT 10"
     ```
   - Optional full SQLite instruction index (`py tools/safe_disasm.py --build-index`) enables fast `insns` SQL queries.
   - Use `tools/inspect_assets.py` for offline `.erp` UI templates/BXML (`archiveint.dll` zstd) and Wwise `SoundbanksInfo.xml` / `bank_memory_map.xml` inspection:
     ```powershell
     py tools/inspect_assets.py erp-list asset_groups/ui_package/ui_templates.erp --filter splash
     py tools/inspect_assets.py erp-cat asset_groups/ui_package/ui_templates.erp splash_screen.uitemplate
     py tools/inspect_assets.py erp-grep asset_groups/ui_package/ui_templates.erp cm_logo
     py tools/inspect_assets.py wwise-events Set_State_
     py tools/inspect_assets.py wwise-banks
     ```
   - If you ever need an ad-hoc Python snippet in `pwsh`, pipe a single-quoted here-string (`@' ... '@ | py -`) rather than `py -c "..."` to avoid PowerShell quote-escaping and Python 3.11 f-string syntax errors.
3. **Implement hooks Denuvo-safely (using `game_rvas.h` as the RVA SSOT)**:
   - Never modify `GridLegends.exe` on disk and never inline-patch `.udata`/`.text` code pages at runtime.
   - Prefer writable `.srdata` `CmuiFunc` vtable hooks (with MSVC static init guard `0x80000001`), SEH-protected heap data writes, or D3D12 COM wrappers.
   - Place **all** new `GridLegends.exe` RVAs in [game_rvas.h](../../../dll/core/game_rvas.h) (`inline constexpr uintptr_t kRva*`) and reuse existing entries from there — never declare local `kRva*` constants or raw RVA hex literals in `.cpp` files. Keep struct member offsets (`kOff*`) and vtable slot indices local to each `.cpp`.
4. **Stage, verify, and deploy**:
   - Build and verify PE32+ exports (`@99..@117`) offline first via `py build_dll.py --stage`.
   - Deploy via `py build_dll.py --apply` and `py build_dll.py --verify` only when `GridLegends.exe` is closed.
5. **Keep docs in sync**:
   - Update [game_rvas.h](../../../dll/core/game_rvas.h) for any new RVAs, [README.md](../../../README.md) for user-facing changes, and [MEMORY_MAP.md](../../../docs/MEMORY_MAP.md) / [RESEARCH_NOTES.md](../../../docs/RESEARCH_NOTES.md) for technical discoveries.
