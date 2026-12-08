#!/usr/bin/env python3
"""
Cached offline disassembly & binary-analysis tool for GRID Legends (x64 / Denuvo).

Because GridLegends.exe is Denuvo-packed on disk, unpacked .udata/.rdata/.srdata
sections are snapshotted once (read-only) from a running GridLegends.exe process
into .cache/gridlegends_cache.sqlite. Afterward, all disassembly, function-bound
resolution, caller scans, string/xref lookups, and vtable dumps run completely
offline in milliseconds.
"""

from __future__ import annotations

import argparse
import ctypes
import ctypes.wintypes as wintypes
import datetime as dt
import os
import pathlib
import sqlite3
import struct
import subprocess
import sys

sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
from tools.common import DEFAULT_GAME_DIR, EXPECTED_EXE_SHA256, EXPECTED_EXE_SIZE, to_host_path

DEFAULT_IMAGE_BASE = 0x140000000
UDATA_RVA = 0x00001000
UDATA_SIZE = 0x01274000
RDATA_RVA = 0x01275000
RDATA_SIZE = 0x00794000
SRDATA_RVA = 0x01A09000
SRDATA_SIZE = 0x00A42000

SNAPSHOT_SECTIONS: list[tuple[str, int, int]] = [
    (".udata", UDATA_RVA, UDATA_SIZE),
    (".rdata", RDATA_RVA, RDATA_SIZE),
    (".srdata", SRDATA_RVA, SRDATA_SIZE),
]

FUNC_SEARCH_BACK = 0x2000
FUNC_SEARCH_FWD = 0x6000
REPO_ROOT = pathlib.Path(__file__).resolve().parent.parent
CACHE_DB_PATH = REPO_ROOT / ".cache" / "gridlegends_cache.sqlite"

PROCESS_VM_READ = 0x0010
PROCESS_QUERY_INFORMATION = 0x0400


def parse_hex(val: str) -> int:
    s = val.strip()
    if s.lower().startswith("0x"):
        return int(s, 16)
    if any(c in "abcdefABCDEF" for c in s):
        return int(s, 16)
    return int(s, 10)


def parse_end_or_len(val: str) -> tuple[bool, int]:
    """Parse either an absolute VA/RVA or a '+len' offset (e.g. '+0x200')."""
    s = val.strip()
    if s.startswith("+"):
        return True, parse_hex(s[1:])
    return False, parse_hex(s)


def normalize_va(addr: int, base_va: int) -> int:
    """Allow either full VA (0x140DD5A60) or module-relative RVA (0xDD5A60)."""
    if addr < 0x10000000:
        return base_va + addr
    return addr


def _require_capstone():
    try:
        import capstone  # type: ignore

        return capstone
    except ImportError as exc:
        raise RuntimeError(
            "Python 'capstone' package is required for disassembly (install via: py -m pip install capstone)"
        ) from exc


def _open_cache_db() -> sqlite3.Connection:
    CACHE_DB_PATH.parent.mkdir(parents=True, exist_ok=True)
    conn = sqlite3.connect(str(CACHE_DB_PATH))
    conn.execute("PRAGMA journal_mode=WAL")
    conn.execute("PRAGMA synchronous=NORMAL")
    conn.execute("CREATE TABLE IF NOT EXISTS meta (k TEXT PRIMARY KEY, v TEXT NOT NULL)")
    conn.execute(
        "CREATE TABLE IF NOT EXISTS sections ("
        "name TEXT PRIMARY KEY, rva INTEGER NOT NULL, size INTEGER NOT NULL, data BLOB NOT NULL)"
    )
    conn.execute(
        "CREATE TABLE IF NOT EXISTS insns ("
        "va INTEGER PRIMARY KEY, size INTEGER NOT NULL, asm TEXT NOT NULL)"
    )
    conn.execute(
        "CREATE TABLE IF NOT EXISTS funcs ("
        "start_va INTEGER PRIMARY KEY, stop_va INTEGER NOT NULL)"
    )
    return conn


def _find_game_pid() -> int | None:
    if os.name != "nt":
        return None
    out = subprocess.check_output(
        [
            "powershell",
            "-NoProfile",
            "-Command",
            "(Get-Process -Name 'GridLegends' -ErrorAction SilentlyContinue | Select-Object -First 1).Id",
        ],
        text=True,
    ).strip()
    return int(out) if out.isdigit() else None


def _get_module_base_win(pid: int) -> int:
    """Query main module base address of GridLegends.exe via PowerShell."""
    out = subprocess.check_output(
        [
            "powershell",
            "-NoProfile",
            "-Command",
            f"(Get-Process -Id {pid}).MainModule.BaseAddress.ToInt64()",
        ],
        text=True,
    ).strip()
    return int(out) if out.isdigit() else DEFAULT_IMAGE_BASE


def _read_process_memory(handle: int, addr: int, size: int) -> bytes:
    k32 = ctypes.windll.kernel32
    k32.ReadProcessMemory.argtypes = [
        wintypes.HANDLE,
        ctypes.c_void_p,
        ctypes.c_void_p,
        ctypes.c_size_t,
        ctypes.POINTER(ctypes.c_size_t),
    ]
    k32.ReadProcessMemory.restype = wintypes.BOOL

    buf = bytearray(size)
    chunk_size = 1024 * 1024
    offset = 0
    while offset < size:
        n = min(chunk_size, size - offset)
        tmp = (ctypes.c_char * n)()
        read_n = ctypes.c_size_t(0)
        ok = k32.ReadProcessMemory(handle, ctypes.c_void_p(addr + offset), tmp, n, ctypes.byref(read_n))
        if not ok or read_n.value == 0:
            raise RuntimeError(
                f"ReadProcessMemory failed at 0x{addr + offset:X} (size=0x{n:X}, err={ctypes.GetLastError()})"
            )
        buf[offset : offset + read_n.value] = tmp.raw[: read_n.value]
        offset += read_n.value
    return bytes(buf)


def take_snapshot(conn: sqlite3.Connection, pid: int | None = None) -> int:
    if os.name != "nt":
        raise RuntimeError("Live process snapshotting is supported on Windows only.")

    if pid is None:
        pid = _find_game_pid()
    if pid is None:
        raise RuntimeError(
            "GridLegends.exe is not running. Launch the game to the menu/track once and run:\n"
            "  py tools/safe_disasm.py --snapshot"
        )

    base_va = _get_module_base_win(pid)
    k32 = ctypes.windll.kernel32
    k32.OpenProcess.argtypes = [wintypes.DWORD, wintypes.BOOL, wintypes.DWORD]
    k32.OpenProcess.restype = wintypes.HANDLE
    k32.CloseHandle.argtypes = [wintypes.HANDLE]
    k32.CloseHandle.restype = wintypes.BOOL

    handle = k32.OpenProcess(PROCESS_VM_READ | PROCESS_QUERY_INFORMATION, False, pid)
    if not handle:
        raise RuntimeError(f"OpenProcess(PID={pid}) failed (err={ctypes.GetLastError()})")

    try:
        # Sanity-check MZ + PE header at base_va
        hdr = _read_process_memory(handle, base_va, 0x1000)
        if hdr[:2] != b"MZ":
            raise RuntimeError(f"Unexpected header at base 0x{base_va:X} (expected MZ)")

        # Read actual PE section table so sizes always match the running binary
        pe_off = struct.unpack_from("<I", hdr, 0x3C)[0]
        num_sec = struct.unpack_from("<H", hdr, pe_off + 6)[0]
        opt_sz = struct.unpack_from("<H", hdr, pe_off + 20)[0]
        sec_off = pe_off + 24 + opt_sz
        pe_secs: dict[str, tuple[int, int]] = {}
        for i in range(num_sec):
            raw_name = hdr[sec_off + i * 40 : sec_off + i * 40 + 8].split(b"\x00")[0].decode("ascii", "ignore")
            vsz, rva = struct.unpack_from("<II", hdr, sec_off + i * 40 + 8)
            pe_secs[raw_name] = (rva, vsz)

        captured: list[tuple[str, int, int, bytes]] = []
        for sec_name, fallback_rva, fallback_size in SNAPSHOT_SECTIONS:
            rva, vsz = pe_secs.get(sec_name, (fallback_rva, fallback_size))
            # Page-align size down/up safely to what's mapped
            size = (vsz + 0xFFF) & ~0xFFF if vsz else fallback_size
            print(f"Snapshotting {sec_name:7s} @ 0x{base_va + rva:X} (rva=0x{rva:X}, {size / (1024 * 1024):.2f} MB)...")
            blob = _read_process_memory(handle, base_va + rva, size)
            captured.append((sec_name, rva, size, blob))
    finally:
        k32.CloseHandle(handle)

    now_utc = dt.datetime.now(dt.timezone.utc).strftime("%Y-%m-%dT%H:%M:%SZ")
    with conn:
        conn.execute("DELETE FROM sections")
        conn.execute("DELETE FROM insns")
        conn.execute("DELETE FROM funcs")
        conn.executemany(
            "INSERT INTO sections (name, rva, size, data) VALUES (?, ?, ?, ?)",
            captured,
        )
        meta_rows = [
            ("exe_size", str(EXPECTED_EXE_SIZE)),
            ("exe_sha256", EXPECTED_EXE_SHA256),
            ("base_va", str(base_va)),
            ("snapshot_utc", now_utc),
            ("full_index", "0"),
        ]
        conn.executemany("INSERT OR REPLACE INTO meta (k, v) VALUES (?, ?)", meta_rows)

    total_mb = sum(len(b) for _, _, _, b in captured) / (1024 * 1024)
    print(f"Cached {len(captured)} unpacked sections ({total_mb:.2f} MB) in {CACHE_DB_PATH}")
    load_pdata_from_exe(conn, base_va, quiet=False)
    return base_va


def _find_game_exe_path(exe_override: str | None = None) -> pathlib.Path | None:
    if exe_override:
        p = pathlib.Path(to_host_path(exe_override))
        return p if p.is_file() else None
    p = pathlib.Path(to_host_path(DEFAULT_GAME_DIR)) / "GridLegends.exe"
    return p if p.is_file() else None


def load_pdata_from_exe(
    conn: sqlite3.Connection,
    base_va: int,
    exe_override: str | None = None,
    quiet: bool = False,
) -> int:
    """Load exact x64 RUNTIME_FUNCTION bounds from the unencrypted PE Exception Table (.pdata) on disk."""
    exe_path = _find_game_exe_path(exe_override)
    if exe_path is None:
        if not quiet:
            print("Note: GridLegends.exe not found on disk; skipping offline .pdata function-table import.")
        return 0

    with open(exe_path, "rb") as f:
        hdr = f.read(0x1000)
        if len(hdr) < 0x100 or hdr[:2] != b"MZ":
            return 0
        pe_off = struct.unpack_from("<I", hdr, 0x3C)[0]
        num_sec = struct.unpack_from("<H", hdr, pe_off + 6)[0]
        opt_sz = struct.unpack_from("<H", hdr, pe_off + 20)[0]
        # PE32+ DataDirectory[3] = Exception Table (.pdata)
        exc_rva, exc_sz = struct.unpack_from("<II", hdr, pe_off + 24 + 112 + 3 * 8)
        if exc_rva == 0 or exc_sz < 12:
            return 0

        sec_off = pe_off + 24 + opt_sz
        pdata_file_off = None
        udata_rva, udata_size = UDATA_RVA, UDATA_SIZE
        for i in range(num_sec):
            raw_name = hdr[sec_off + i * 40 : sec_off + i * 40 + 8].split(b"\x00")[0].decode("ascii", "ignore")
            vsz, srva, rsz, rptr = struct.unpack_from("<IIII", hdr, sec_off + i * 40 + 8)
            if raw_name == ".udata":
                udata_rva, udata_size = srva, vsz
            span = max(vsz, rsz)
            if srva <= exc_rva < srva + span:
                pdata_file_off = rptr + (exc_rva - srva)

        if pdata_file_off is None:
            return 0

        f.seek(pdata_file_off)
        pdata = f.read(exc_sz)

    udata_end = udata_rva + udata_size
    rows: list[tuple[int, int]] = []
    n_entries = len(pdata) // 12
    for i in range(n_entries):
        begin_rva, end_rva, _unwind = struct.unpack_from("<III", pdata, i * 12)
        if udata_rva <= begin_rva < end_rva <= udata_end:
            rows.append((base_va + begin_rva, base_va + end_rva))

    if not rows:
        return 0

    with conn:
        conn.execute("DELETE FROM funcs")
        conn.executemany("INSERT OR REPLACE INTO funcs (start_va, stop_va) VALUES (?, ?)", rows)
        conn.execute("INSERT OR REPLACE INTO meta (k, v) VALUES ('pdata_loaded', '1')")
        conn.execute("INSERT OR REPLACE INTO meta (k, v) VALUES ('pdata_count', ?)", (str(len(rows)),))

    if not quiet:
        print(f"Loaded {len(rows):,} exact RUNTIME_FUNCTION bounds from {exe_path.name} (.pdata)")
    return len(rows)


class SectionStore:
    """In-memory view of cached unpacked sections loaded from SQLite."""

    def __init__(self, conn: sqlite3.Connection) -> None:
        self.conn = conn
        row = conn.execute("SELECT v FROM meta WHERE k = 'base_va'").fetchone()
        self.base_va = int(row[0]) if row else DEFAULT_IMAGE_BASE
        self.sections: dict[str, tuple[int, int, bytes]] = {}
        for name, rva, size, data in conn.execute("SELECT name, rva, size, data FROM sections"):
            self.sections[name] = (rva, size, data)

    def has_snapshot(self) -> bool:
        return ".udata" in self.sections and ".rdata" in self.sections and ".srdata" in self.sections

    def read_bytes(self, va: int, size: int) -> bytes | None:
        rva = va - self.base_va
        for srva, ssize, data in self.sections.values():
            if srva <= rva and rva + size <= srva + ssize:
                off = rva - srva
                return data[off : off + size]
        return None

    def read_u64(self, va: int) -> int | None:
        b = self.read_bytes(va, 8)
        return struct.unpack("<Q", b)[0] if b else None

    def read_f32(self, va: int) -> float | None:
        b = self.read_bytes(va, 4)
        return struct.unpack("<f", b)[0] if b else None

    def read_cstr(self, va: int, max_len: int = 72) -> str | None:
        rva = va - self.base_va
        for name in (".rdata", ".srdata"):
            sec = self.sections.get(name)
            if not sec:
                continue
            srva, ssize, data = sec
            if srva <= rva < srva + ssize:
                off = rva - srva
                end = data.find(b"\x00", off, min(ssize, off + max_len))
                if end == -1 or end - off < 2:
                    return None
                raw = data[off:end]
                if all(0x20 <= ch < 0x7F for ch in raw):
                    return raw.decode("ascii")
        return None

    def section_of(self, va: int) -> str | None:
        rva = va - self.base_va
        for name, (srva, ssize, _data) in self.sections.items():
            if srva <= rva < srva + ssize:
                return name
        return None


def _ensure_snapshot(conn: sqlite3.Connection) -> SectionStore:
    store = SectionStore(conn)
    if store.has_snapshot():
        row = conn.execute("SELECT v FROM meta WHERE k = 'pdata_loaded'").fetchone()
        if not row or row[0] != "1":
            load_pdata_from_exe(conn, store.base_va, quiet=True)
        return store
    if _find_game_pid() is not None:
        take_snapshot(conn)
        return SectionStore(conn)
    raise RuntimeError(
        f"No unpacked section cache found at {CACHE_DB_PATH} and GridLegends.exe is not running.\n"
        "Launch GRID Legends once and run:\n"
        "  py tools/safe_disasm.py --snapshot"
    )


def _annotate_rip_operand(store: SectionStore, va: int, size: int, asm: str) -> str:
    if "rip + " not in asm and "rip - " not in asm:
        return ""
    sign = 1 if "rip + " in asm else -1
    tok = "rip + " if sign == 1 else "rip - "
    try:
        disp_str = asm.split(tok, 1)[1].split("]", 1)[0].strip()
        disp = int(disp_str, 16)
    except ValueError:
        return ""
    target = va + size + sign * disp
    sec = store.section_of(target)
    if not sec:
        return ""
    s = store.read_cstr(target)
    if s:
        return f"  ; [0x{target:X} {sec}] {s!r}"
    if any(m in asm for m in ("movss", "mulss", "addss", "subss", "divss", "comiss", "minss", "maxss", "ucomiss")):
        fv = store.read_f32(target)
        if fv is not None:
            return f"  ; [0x{target:X} {sec}] f32={fv:.6g}"
    if sec == ".srdata":
        return f"  ; [0x{target:X} .srdata rva=0x{target - store.base_va:X}]"
    return f"  ; [0x{target:X} {sec}]"


def _disasm_and_cache(store: SectionStore, start_va: int, stop_va: int) -> list[tuple[int, int, str]]:
    """Disassemble start_va..stop_va from cached .udata and store decoded rows in SQLite."""
    # Fast path: check if entire range is already cached in insns
    full_idx = store.conn.execute("SELECT v FROM meta WHERE k = 'full_index'").fetchone()
    if full_idx and full_idx[0] == "1":
        rows = store.conn.execute(
            "SELECT va, size, asm FROM insns WHERE va >= ? AND va < ? ORDER BY va",
            (start_va, stop_va),
        ).fetchall()
        if rows:
            return rows

    code = store.read_bytes(start_va, stop_va - start_va)
    if code is None:
        raise RuntimeError(f"Range 0x{start_va:X}..0x{stop_va:X} is outside cached sections.")

    capstone = _require_capstone()
    md = capstone.Cs(capstone.CS_ARCH_X86, capstone.CS_MODE_64)
    rows: list[tuple[int, int, str]] = []
    for addr, size, mnem, op_str in md.disasm_lite(code, start_va):
        asm = f"{mnem} {op_str}".strip()
        rows.append((addr, size, asm))

    if rows:
        with store.conn:
            store.conn.executemany(
                "INSERT OR REPLACE INTO insns (va, size, asm) VALUES (?, ?, ?)",
                rows,
            )
    return rows


def _lookup_enclosing_func(store: SectionStore, va: int) -> tuple[int, int] | None:
    hit = store.conn.execute(
        "SELECT start_va, stop_va FROM funcs WHERE start_va <= ? AND stop_va > ? ORDER BY start_va DESC LIMIT 1",
        (va, va),
    ).fetchone()
    return (int(hit[0]), int(hit[1])) if hit else None


def _resolve_func_bounds(store: SectionStore, target_va: int) -> tuple[int, int]:
    # Check cached / .pdata function bounds first
    hit = _lookup_enclosing_func(store, target_va)
    if hit:
        return hit

    udata_rva, udata_size, udata = store.sections[".udata"]
    udata_start = store.base_va + udata_rva
    udata_end = udata_start + udata_size
    if not (udata_start <= target_va < udata_end):
        raise RuntimeError(f"0x{target_va:X} is outside .udata (0x{udata_start:X}..0x{udata_end:X})")

    # Scan backward in raw bytes for int3 (0xCC) padding before target_va
    rel = target_va - udata_start
    back_lo = max(0, rel - FUNC_SEARCH_BACK)
    # Find last run of >= 1 0xCC followed by 16-byte aligned non-CC start, or >= 2 0xCC bytes
    func_rel = max(0, (rel - 0x80) & ~0xF)
    i = rel - 1
    while i > back_lo:
        if udata[i] == 0xCC:
            # Check if next byte is non-CC and 16-byte aligned (MSVC function alignment) or 2+ CCs precede it
            cand = i + 1
            if cand <= rel and udata[cand] != 0xCC:
                if (cand & 0xF) == 0 or (i > back_lo and udata[i - 1] == 0xCC):
                    func_rel = cand
                    break
        i -= 1

    func_start = udata_start + func_rel
    scan_end = min(udata_end, max(target_va + 0x200, func_start + FUNC_SEARCH_FWD))
    rows = _disasm_and_cache(store, func_start, scan_end)

    func_stop = scan_end
    for va, size, asm in rows:
        if va > target_va and asm == "int3":
            func_stop = va
            break

    with store.conn:
        store.conn.execute(
            "INSERT OR REPLACE INTO funcs (start_va, stop_va) VALUES (?, ?)",
            (func_start, func_stop),
        )
    return func_start, func_stop


def _filter_and_format(store: SectionStore, rows: list[tuple[int, int, str]], max_lines: int) -> list[str]:
    out: list[str] = []
    int3_run = 0
    for va, size, asm in rows:
        if asm == "int3":
            int3_run += 1
            if int3_run <= 2:
                out.append(f"  0x{va:X}: {asm}")
            elif int3_run == 3:
                out.append("  ... (int3 padding)")
            continue
        int3_run = 0
        note = _annotate_rip_operand(store, va, size, asm)
        out.append(f"  0x{va:X}: {asm}{note}")

    if max_lines > 0 and len(out) > max_lines:
        out = out[:max_lines] + [f"... truncated ({len(out) - max_lines} more lines)"]
    return out


def cmd_callers(store: SectionStore, target_va: int, limit: int) -> None:
    udata_rva, _udata_size, udata = store.sections[".udata"]
    udata_start = store.base_va + udata_rva
    target_rel = target_va - udata_start

    hits: list[tuple[int, str]] = []
    for opcode, mnem in ((0xE8, "call"), (0xE9, "jmp")):
        needle = bytes([opcode])
        pos = 0
        while True:
            idx = udata.find(needle, pos)
            if idx == -1 or idx + 5 > len(udata):
                break
            pos = idx + 1
            disp = struct.unpack_from("<i", udata, idx + 1)[0]
            if idx + 5 + disp == target_rel:
                hits.append((udata_start + idx, mnem))

    hits.sort()
    print(f"Callers/jumps to 0x{target_va:X} (rva=0x{target_va - store.base_va:X}): {len(hits)} hit(s)")
    for va, mnem in hits[:limit]:
        fn = _lookup_enclosing_func(store, va)
        fn_note = f"  [in func 0x{fn[0] - store.base_va:X}+0x{va - fn[0]:X}]" if fn else ""
        print(f"  0x{va:X} (rva=0x{va - store.base_va:X}): {mnem} 0x{target_va:X}{fn_note}")
    if len(hits) > limit:
        print(f"  ... ({len(hits) - limit} more)")


def cmd_strings(store: SectionStore, substr: str, limit: int) -> None:
    needle = substr.encode("utf-8")
    needle_low = needle.lower()
    hits: list[tuple[str, int, str]] = []
    for sec_name in (".rdata", ".srdata"):
        srva, ssize, data = store.sections[sec_name]
        data_low = data.lower()
        pos = 0
        while len(hits) < limit:
            idx = data_low.find(needle_low, pos)
            if idx == -1:
                break
            pos = idx + 1
            # Walk back to start of null-terminated string
            s_start = idx
            while s_start > 0 and 0x20 <= data[s_start - 1] < 0x7F and idx - s_start < 128:
                s_start -= 1
            s_end = data.find(b"\x00", idx, min(ssize, idx + 192))
            if s_end == -1:
                s_end = min(ssize, idx + 64)
            text = data[s_start:s_end].decode("ascii", "replace")
            va = store.base_va + srva + s_start
            if not hits or hits[-1][1] != va:
                hits.append((sec_name, va, text))

    print(f"Strings matching {substr!r}: {len(hits)} shown (limit={limit})")
    for sec_name, va, text in hits:
        print(f"  0x{va:X} (rva=0x{va - store.base_va:X} {sec_name}): {text!r}")


def cmd_xrefs(store: SectionStore, target_va: int, limit: int) -> None:
    """Find RIP-relative 32-bit displacements in .udata targeting target_va."""
    udata_rva, _udata_size, udata = store.sections[".udata"]
    udata_start = store.base_va + udata_rva
    capstone = _require_capstone()
    md = capstone.Cs(capstone.CS_ARCH_X86, capstone.CS_MODE_64)

    # Scan for any 4-byte little-endian disp32 where (va_after_disp) + disp32 == target_va
    # Check common RIP-relative instruction prefixes: ModRM with mod=00, rm=101 (x5 / xD) before disp32
    hits: list[tuple[int, str]] = []
    base_diff = target_va - udata_start
    # Fast Python sweep over ModRM RIP-relative sites (48/4C 8D/8B/89, F3 0F 10/58/59/5C/5E, 0F 28/2F, etc.)
    n = len(udata)
    for i in range(2, n - 4):
        modrm = udata[i - 1]
        if (modrm & 0xC7) != 0x05:
            continue
        disp = struct.unpack_from("<i", udata, i)[0]
        if i + 4 + disp != base_diff:
            continue
        # Decode a tiny window around i to confirm it's a real RIP-relative instruction
        win_lo = max(0, i - 8)
        win_hi = min(n, i + 8)
        for addr, size, mnem, op_str in md.disasm_lite(udata[win_lo:win_hi], udata_start + win_lo):
            if addr <= udata_start + i < addr + size and "rip" in op_str:
                asm = f"{mnem} {op_str}".strip()
                if not hits or hits[-1][0] != addr:
                    hits.append((addr, asm))
                break
        if len(hits) >= limit:
            break

    print(f"RIP-relative xrefs to 0x{target_va:X} (rva=0x{target_va - store.base_va:X}): {len(hits)} hit(s)")
    for va, asm in hits:
        fn = _lookup_enclosing_func(store, va)
        fn_note = f"  [in func 0x{fn[0] - store.base_va:X}+0x{va - fn[0]:X}]" if fn else ""
        print(f"  0x{va:X} (rva=0x{va - store.base_va:X}): {asm}{fn_note}")


def cmd_ptr_xrefs(store: SectionStore, target_va: int, limit: int) -> None:
    """Find 8-byte aligned 64-bit pointers to target_va inside cached .rdata/.srdata."""
    needle = struct.pack("<Q", target_va)
    hits: list[tuple[str, int]] = []
    for sec_name in (".rdata", ".srdata"):
        sec = store.sections.get(sec_name)
        if not sec:
            continue
        srva, _ssize, data = sec
        pos = 0
        while len(hits) < limit:
            idx = data.find(needle, pos)
            if idx == -1:
                break
            pos = idx + 1
            if (idx & 7) != 0:
                continue
            hits.append((sec_name, store.base_va + srva + idx))

    print(f"64-bit pointer xrefs to 0x{target_va:X} (rva=0x{target_va - store.base_va:X}): {len(hits)} hit(s)")
    for sec_name, va in hits:
        print(f"  0x{va:X} (rva=0x{va - store.base_va:X} {sec_name})")


def cmd_vtable(store: SectionStore, vt_va: int, count: int) -> None:
    print(f"VTable @ 0x{vt_va:X} (rva=0x{vt_va - store.base_va:X}, section={store.section_of(vt_va)}):")
    for i in range(count):
        fn = store.read_u64(vt_va + i * 8)
        if fn is None:
            break
        sec = store.section_of(fn)
        rva_note = f" (rva=0x{fn - store.base_va:X} {sec})" if sec else ""
        print(f"  [{i:2d}] +0x{i * 8:02X}: 0x{fn:016X}{rva_note}")


def cmd_qwords(store: SectionStore, start_va: int, count: int) -> None:
    """Dump 64-bit QWORDs from cached sections with pointer/string/float annotations."""
    sec = store.section_of(start_va)
    print(f"QWORDs @ 0x{start_va:X} (rva=0x{start_va - store.base_va:X}, section={sec}):")
    for i in range(count):
        va = start_va + i * 8
        raw = store.read_bytes(va, 8)
        if raw is None:
            break
        q = struct.unpack("<Q", raw)[0]
        target_sec = store.section_of(q)
        note = ""
        if target_sec:
            s = store.read_cstr(q)
            if s:
                note = f"  -> {target_sec} rva=0x{q - store.base_va:X} {s!r}"
            else:
                note = f"  -> {target_sec} rva=0x{q - store.base_va:X}"
        elif q != 0:
            u0, u1 = struct.unpack("<II", raw)
            f0, f1 = struct.unpack("<ff", raw)
            note = f"  (u32=0x{u0:X},0x{u1:X} | f32={f0:.4g},{f1:.4g})"
        print(f"  +0x{i * 8:03X} [0x{va:X}]: 0x{q:016X}{note}")


def cmd_hexdump(store: SectionStore, start_va: int, size: int) -> None:
    """Print a hex + ASCII dump of cached section bytes."""
    raw = store.read_bytes(start_va, size)
    if raw is None:
        raise RuntimeError(f"Range 0x{start_va:X}..0x{start_va + size:X} is outside cached sections.")
    sec = store.section_of(start_va)
    print(f"Hexdump @ 0x{start_va:X} (rva=0x{start_va - store.base_va:X}, size=0x{size:X}, section={sec}):")
    for off in range(0, len(raw), 16):
        chunk = raw[off : off + 16]
        hex_part = " ".join(f"{b:02X}" for b in chunk)
        asc_part = "".join(chr(b) if 0x20 <= b < 0x7F else "." for b in chunk)
        print(f"  0x{start_va + off:X} (+0x{off:03X}): {hex_part:<47s}  |{asc_part}|")


def cmd_sql(conn: sqlite3.Connection, query: str, limit: int) -> None:
    """Run a read-only SELECT query against .cache/gridlegends_cache.sqlite."""
    q = query.strip()
    if not q.lower().startswith(("select", "pragma", "explain", "with")):
        raise RuntimeError("--sql only permits read-only SELECT/PRAGMA/WITH queries.")
    cur = conn.execute(q)
    cols = [d[0] for d in (cur.description or [])]
    rows = cur.fetchmany(limit)
    if cols:
        print(" | ".join(cols))
        print("-" * max(16, len(" | ".join(cols))))
    for row in rows:
        fmt = []
        for v in row:
            if isinstance(v, bytes):
                fmt.append(f"<blob {len(v)}B>")
            elif isinstance(v, int) and v >= 0x100000000:
                fmt.append(f"0x{v:X}")
            else:
                fmt.append(str(v))
        print(" | ".join(fmt))
    print(f"({len(rows)} row(s) shown, limit={limit})")


def cmd_build_index(store: SectionStore) -> None:
    """Pre-index all of .udata into SQLite insns table for arbitrary SQL LIKE queries."""
    capstone = _require_capstone()
    md = capstone.Cs(capstone.CS_ARCH_X86, capstone.CS_MODE_64)
    udata_rva, udata_size, udata = store.sections[".udata"]
    udata_start = store.base_va + udata_rva
    print(f"Indexing .udata ({udata_size / (1024 * 1024):.2f} MB) into {CACHE_DB_PATH} ...")

    batch: list[tuple[int, int, str]] = []
    total = 0
    chunk_size = 512 * 1024
    with store.conn:
        store.conn.execute("DELETE FROM insns")
        offset = 0
        while offset < udata_size:
            end = min(udata_size, offset + chunk_size)
            # Snap chunk boundary forward onto an int3 run if nearby so instructions don't split
            if end < udata_size:
                cc = udata.find(b"\xCC\xCC", end, min(udata_size, end + 0x400))
                if cc != -1:
                    end = cc + 2
            for addr, size, mnem, op_str in md.disasm_lite(udata[offset:end], udata_start + offset):
                batch.append((addr, size, f"{mnem} {op_str}".strip()))
            store.conn.executemany("INSERT OR REPLACE INTO insns (va, size, asm) VALUES (?, ?, ?)", batch)
            total += len(batch)
            batch.clear()
            offset = end
        store.conn.execute("INSERT OR REPLACE INTO meta (k, v) VALUES ('full_index', '1')")
    print(f"Indexed {total:,} instructions into {CACHE_DB_PATH}")


def cmd_status() -> None:
    if not CACHE_DB_PATH.exists():
        print(f"Cache does not exist yet: {CACHE_DB_PATH}")
        print("Launch GRID Legends once and run: py tools/safe_disasm.py --snapshot")
        return
    conn = _open_cache_db()
    try:
        meta = dict(conn.execute("SELECT k, v FROM meta").fetchall())
        secs = conn.execute("SELECT name, rva, size FROM sections ORDER BY rva").fetchall()
        n_insns = conn.execute("SELECT COUNT(*) FROM insns").fetchone()[0]
        n_funcs = conn.execute("SELECT COUNT(*) FROM funcs").fetchone()[0]
    finally:
        conn.close()
    db_mb = CACHE_DB_PATH.stat().st_size / (1024 * 1024)
    print(f"Cache DB   : {CACHE_DB_PATH} ({db_mb:.2f} MB)")
    print(f"Snapshot   : {meta.get('snapshot_utc', 'none')} (base=0x{int(meta.get('base_va', DEFAULT_IMAGE_BASE)):X})")
    print(
        f"Full index : {meta.get('full_index', '0')} | pdata={meta.get('pdata_loaded', '0')} "
        f"| cached insns={n_insns:,} | cached funcs={n_funcs:,}"
    )
    for name, rva, size in secs:
        print(f"  section {name:7s}: rva=0x{rva:08X} size=0x{size:08X} ({size / (1024 * 1024):.2f} MB)")


def main() -> int:
    p = argparse.ArgumentParser(
        description="Cached offline disassembly & binary analysis viewer for GRID Legends (x64 / Denuvo)."
    )
    p.add_argument("start", nargs="?", type=parse_hex, help="Start VA or RVA in .udata (e.g. 0x140DD5A60 or 0xDD5A60)")
    p.add_argument("stop", nargs="?", type=str, help="Stop VA/RVA or +length (e.g. 0x140DD5C00 or +0x200)")
    p.add_argument("-s", "--start", dest="opt_start", type=parse_hex, help="Start VA/RVA (alias for positional start)")
    p.add_argument("-e", "--end", dest="opt_stop", type=str, help="Stop VA/RVA or +length (alias for positional stop)")
    p.add_argument("-l", "--length", dest="opt_len", type=parse_hex, help="Byte length to disassemble from start")
    p.add_argument("--snapshot", action="store_true", help="Snapshot unpacked .udata/.rdata/.srdata from running GridLegends.exe")
    p.add_argument("--load-pdata", action="store_true", help="Import exact x64 RUNTIME_FUNCTION bounds from GridLegends.exe .pdata on disk")
    p.add_argument("--exe", type=str, default=None, help="Optional path to GridLegends.exe for --load-pdata")
    p.add_argument("--pid", type=int, default=None, help="Optional GridLegends.exe PID for --snapshot")
    p.add_argument("--status", action="store_true", help="Show cache status and stats")
    p.add_argument("--build-index", action="store_true", help="Pre-index full .udata into SQLite insns table")
    p.add_argument("--func", type=parse_hex, help="Resolve enclosing function around VA/RVA (uses .pdata when loaded)")
    p.add_argument("--callers", type=parse_hex, help="Find all call/jmp rel32 callers of target VA/RVA")
    p.add_argument("--strings", type=str, help="Search cached .rdata/.srdata ASCII strings (case-insensitive)")
    p.add_argument("--xrefs", type=parse_hex, help="Find RIP-relative xrefs in .udata to target VA/RVA")
    p.add_argument("--ptr-xrefs", type=parse_hex, help="Find 8-byte aligned 64-bit pointers in .rdata/.srdata to target VA/RVA")
    p.add_argument("--vtable", type=parse_hex, help="Dump 64-bit vtable slots at VA/RVA")
    p.add_argument("--qwords", type=parse_hex, help="Dump annotated 64-bit QWORDs at VA/RVA in cached sections")
    p.add_argument("--hexdump", type=parse_hex, help="Hex + ASCII dump at VA/RVA in cached sections")
    p.add_argument("--size", type=parse_hex, default=0x100, help="Byte size for --hexdump (default: 0x100)")
    p.add_argument("--sql", type=str, help="Run a read-only SELECT query against .cache/gridlegends_cache.sqlite")
    p.add_argument("--count", type=int, default=24, help="Slot/entry count for --vtable/--qwords (default: 24)")
    p.add_argument("--limit", type=int, default=30, help="Max results for --callers/--strings/--xrefs/--ptr-xrefs/--sql (default: 30)")
    p.add_argument("--max-lines", type=int, default=0, help="Max disassembly lines to print (0 = unlimited)")
    args = p.parse_args()

    if args.status:
        cmd_status()
        return 0

    start_arg = args.opt_start if args.opt_start is not None else args.start
    stop_arg = args.opt_stop if args.opt_stop is not None else args.stop

    has_action = any(
        x is not None and x is not False
        for x in (
            args.snapshot,
            args.load_pdata,
            args.build_index,
            args.callers,
            args.strings,
            args.xrefs,
            args.ptr_xrefs,
            args.vtable,
            args.qwords,
            args.hexdump,
            args.sql,
            args.func,
            start_arg,
        )
    )
    if not has_action:
        p.print_help()
        return 0

    conn = _open_cache_db()
    try:
        if args.snapshot:
            take_snapshot(conn, args.pid)
            return 0
        if args.sql is not None:
            cmd_sql(conn, args.sql, args.limit)
            return 0

        store = _ensure_snapshot(conn)

        if args.load_pdata:
            load_pdata_from_exe(conn, store.base_va, exe_override=args.exe, quiet=False)
            return 0
        if args.build_index:
            cmd_build_index(store)
            return 0
        if args.callers is not None:
            cmd_callers(store, normalize_va(args.callers, store.base_va), args.limit)
            return 0
        if args.strings is not None:
            cmd_strings(store, args.strings, args.limit)
            return 0
        if args.xrefs is not None:
            cmd_xrefs(store, normalize_va(args.xrefs, store.base_va), args.limit)
            return 0
        if args.ptr_xrefs is not None:
            cmd_ptr_xrefs(store, normalize_va(args.ptr_xrefs, store.base_va), args.limit)
            return 0
        if args.vtable is not None:
            cmd_vtable(store, normalize_va(args.vtable, store.base_va), args.count)
            return 0
        if args.qwords is not None:
            cmd_qwords(store, normalize_va(args.qwords, store.base_va), args.count)
            return 0
        if args.hexdump is not None:
            cmd_hexdump(store, normalize_va(args.hexdump, store.base_va), args.size)
            return 0

        if args.func is not None:
            target = normalize_va(args.func, store.base_va)
            start_va, stop_va = _resolve_func_bounds(store, target)
            rows = _disasm_and_cache(store, start_va, stop_va)
            src = "pdata" if store.conn.execute("SELECT v FROM meta WHERE k = 'pdata_loaded'").fetchone() else "heuristic"
            print(
                f"GridLegends.exe (cached .udata, {src}): func 0x{start_va:X}..0x{stop_va:X} "
                f"(rva 0x{start_va - store.base_va:X}, size=0x{stop_va - start_va:X})"
            )
            print("\n".join(_filter_and_format(store, rows, max(args.max_lines, 0))))
            return 0

        if start_arg is not None:
            start_va = normalize_va(start_arg, store.base_va)
            if args.opt_len is not None:
                stop_va = start_va + args.opt_len
            elif stop_arg is not None:
                is_rel, val = parse_end_or_len(stop_arg)
                stop_va = (start_va + val) if is_rel else normalize_va(val, store.base_va)
            else:
                stop_va = start_va + 0x100
            if stop_va <= start_va:
                p.error("stop must be greater than start.")
            rows = _disasm_and_cache(store, start_va, stop_va)
            print(f"GridLegends.exe (cached .udata): 0x{start_va:X}..0x{stop_va:X}")
            print("\n".join(_filter_and_format(store, rows, max(args.max_lines, 0))))
            return 0

        p.print_help()
        return 0
    finally:
        conn.close()


if __name__ == "__main__":
    raise SystemExit(main())
