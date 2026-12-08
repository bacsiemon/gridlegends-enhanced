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
   - Read [MEMORY_MAP.md](../../../docs/MEMORY_MAP.md) and [RESEARCH_NOTES.md](../../../docs/RESEARCH_NOTES.md) before scanning memory or re-disassembling known functions.
   - Follow [PATCHING_GUIDE.md](../../PATCHING_GUIDE.md) for x64 proxy, Denuvo, SEH, and `.srdata` hooking rules.
2. **Use the cached offline disassembly tool (`.cache/gridlegends_cache.sqlite`)**:
   - Because `GridLegends.exe` is Denuvo-packed on disk, snapshot the unpacked `.udata`/`.rdata`/`.srdata` sections once while the game is running:
     ```powershell
     py tools/safe_disasm.py --snapshot
     ```
   - Afterward, inspect functions, callers, strings, xrefs, and vtables completely **offline**:
     ```powershell
     py tools/safe_disasm.py --func 0x140DD5A60 --max-lines 80
     py tools/safe_disasm.py 0x140DF3B20 0x140DF3BC0
     py tools/safe_disasm.py --callers 0x140EC8990 --limit 30
     py tools/safe_disasm.py --strings lng_bumper_camera
     py tools/safe_disasm.py --xrefs 0x141A763D0
     py tools/safe_disasm.py --vtable 0x1418489F8 --count 28
     ```
   - Optional full SQLite instruction index (`py tools/safe_disasm.py --build-index`) enables arbitrary `SELECT va, asm FROM insns WHERE asm LIKE ... LIMIT 20` queries against `.cache/gridlegends_cache.sqlite`.
3. **Implement hooks Denuvo-safely**:
   - Never modify `GridLegends.exe` on disk and never inline-patch `.udata`/`.text` code pages at runtime.
   - Prefer writable `.srdata` `CmuiFunc` vtable hooks (with MSVC static init guard `0x80000001`), SEH-protected heap data writes, or D3D12 COM wrappers.
4. **Stage, verify, and deploy**:
   - Build and verify PE32+ exports (`@99..@117`) offline first via `py build_dll.py --stage`.
   - Deploy via `py build_dll.py --apply` and `py build_dll.py --verify` only when `GridLegends.exe` is closed.
5. **Keep docs in sync**:
   - Update [README.md](../../../README.md) for user-facing changes and [MEMORY_MAP.md](../../../docs/MEMORY_MAP.md) / [RESEARCH_NOTES.md](../../../docs/RESEARCH_NOTES.md) for technical discoveries.
