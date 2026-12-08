#!/usr/bin/env python3
"""
Offline game-asset inspector for GRID Legends (.erp ERPK v4 archives & Wwise XML).

Zero external pip dependencies: decompresses zstd ERP payloads via Windows'
built-in C:\\Windows\\System32\\archiveint.dll (libarchive) and falls back to
Python's zstandard/zlib packages when present.
"""

from __future__ import annotations

import argparse
import ctypes
import os
import pathlib
import re
import struct
import sys
import xml.etree.ElementTree as ET
import zlib

sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
from tools.common import DEFAULT_GAME_DIR, to_host_path


_ARCHIVEINT = None


def _get_archiveint():
    global _ARCHIVEINT
    if _ARCHIVEINT is not None:
        return _ARCHIVEINT
    if os.name != "nt":
        return None
    dll_path = r"C:\Windows\System32\archiveint.dll"
    if not os.path.isfile(dll_path):
        return None
    lib = ctypes.WinDLL(dll_path)
    lib.archive_read_new.restype = ctypes.c_void_p
    lib.archive_read_support_filter_zstd.argtypes = [ctypes.c_void_p]
    lib.archive_read_support_format_raw.argtypes = [ctypes.c_void_p]
    lib.archive_read_open_memory.argtypes = [ctypes.c_void_p, ctypes.c_void_p, ctypes.c_size_t]
    lib.archive_read_next_header.argtypes = [ctypes.c_void_p, ctypes.POINTER(ctypes.c_void_p)]
    lib.archive_read_data.argtypes = [ctypes.c_void_p, ctypes.c_void_p, ctypes.c_size_t]
    lib.archive_read_data.restype = ctypes.c_ssize_t
    lib.archive_read_free.argtypes = [ctypes.c_void_p]
    _ARCHIVEINT = lib
    return lib


def decompress_zstd(raw: bytes, expected_size: int = 0) -> bytes:
    """Decompress a raw Zstandard frame using Windows archiveint.dll or python-zstandard."""
    lib = _get_archiveint()
    if lib is not None:
        a = lib.archive_read_new()
        try:
            lib.archive_read_support_filter_zstd(a)
            lib.archive_read_support_format_raw(a)
            if lib.archive_read_open_memory(a, raw, len(raw)) != 0:
                raise RuntimeError("archive_read_open_memory failed")
            entry = ctypes.c_void_p()
            if lib.archive_read_next_header(a, ctypes.byref(entry)) != 0:
                raise RuntimeError("archive_read_next_header failed")
            chunks: list[bytes] = []
            buf_sz = max(65536, expected_size + 64) if expected_size > 0 else 65536
            buf = ctypes.create_string_buffer(buf_sz)
            while True:
                n = lib.archive_read_data(a, buf, buf_sz)
                if n < 0:
                    raise RuntimeError(f"archive_read_data failed ({n})")
                if n == 0:
                    break
                chunks.append(buf.raw[:n])
            return b"".join(chunks)
        finally:
            lib.archive_read_free(a)

    try:
        import zstandard  # type: ignore

        return zstandard.ZstdDecompressor().decompress(raw, max_output_size=max(expected_size, 16 * 1024 * 1024))
    except ImportError as exc:
        raise RuntimeError(
            "No zstd decompressor available (archiveint.dll not found and 'zstandard' package not installed)."
        ) from exc


def resolve_asset_path(path_str: str, game_dir: str | None = None) -> pathlib.Path:
    p = pathlib.Path(to_host_path(path_str))
    if p.is_file():
        return p
    base = pathlib.Path(to_host_path(game_dir or DEFAULT_GAME_DIR))
    rel = base / path_str
    if rel.is_file():
        return rel
    raise FileNotFoundError(f"Asset file not found: {path_str} (also checked {rel})")


def parse_erp(erp_path: pathlib.Path) -> tuple[bytes, int, list[dict]]:
    """Parse an ERPK v4 archive header & resource directory."""
    data = erp_path.read_bytes()
    if len(data) < 0x30 or data[:4] != b"ERPK":
        raise RuntimeError(f"{erp_path} is not a valid ERPK archive (magic={data[:4]!r})")
    ver = struct.unpack_from("<I", data, 4)[0]
    if ver != 4:
        raise RuntimeError(f"Unsupported ERPK version {ver} in {erp_path} (expected 4)")

    info_off, _info_sz, res_off = struct.unpack_from("<QQQ", data, 0x10)
    num_res, _num_temp = struct.unpack_from("<II", data, info_off)

    pos = info_off + 8
    resources: list[dict] = []
    for _ in range(num_res):
        (rec_sz,) = struct.unpack_from("<I", data, pos)
        pos += 4
        rec = data[pos : pos + rec_sz]
        pos += rec_sz

        (nlen,) = struct.unpack_from("<H", rec, 0)
        name = rec[2 : 2 + nlen].rstrip(b"\x00").decode("utf-8", "replace")
        off = 2 + nlen
        rtype = rec[off : off + 16].rstrip(b"\x00").decode("ascii", "replace")
        off += 16
        off += 6  # flags / version / pad
        nfrags = rec[off]
        off += 1
        frags = []
        for _ in range(nfrags):
            ftag = rec[off : off + 4].decode("ascii", "replace")
            off += 4
            foff, funpack = struct.unpack_from("<QQ", rec, off)
            off += 16
            _fver, fcomp = struct.unpack_from("<IB", rec, off)
            off += 5
            (fpack,) = struct.unpack_from("<Q", rec, off)
            off += 8
            frags.append(
                {
                    "tag": ftag,
                    "offset": foff,
                    "packed_size": fpack,
                    "unpacked_size": funpack,
                    "comp": fcomp,
                }
            )
        resources.append({"name": name, "type": rtype, "frags": frags})

    return data, res_off, resources


def read_erp_fragment(data: bytes, res_off: int, frag: dict) -> bytes:
    start = res_off + frag["offset"]
    raw = data[start : start + frag["packed_size"]]
    comp = frag["comp"]
    if comp == 0:
        return raw
    if comp == 1:
        return zlib.decompress(raw)
    if comp == 3 or raw[:4] == b"\x28\xb5\x2f\xfd":
        return decompress_zstd(raw, frag["unpacked_size"])
    return raw


def extract_ascii_strings(blob: bytes, min_len: int = 3) -> list[str]:
    return [m.group(0).decode("ascii", "replace") for m in re.finditer(rb"[\x20-\x7e]{" + str(min_len).encode() + rb",}", blob)]


def cmd_erp_list(args: argparse.Namespace) -> int:
    erp_path = resolve_asset_path(args.erp, args.game_dir)
    _data, _res_off, resources = parse_erp(erp_path)
    flt = args.filter.lower() if args.filter else None
    shown = 0
    matched = 0
    for r in resources:
        if flt and flt not in r["name"].lower() and flt not in r["type"].lower():
            continue
        matched += 1
        if shown < args.limit:
            frags_desc = ", ".join(f"{f['tag']}:{f['unpacked_size']}B(c={f['comp']})" for f in r["frags"])
            print(f"  [{r['type']:14s}] {r['name']}  ({frags_desc})")
            shown += 1
    print(f"ERP {erp_path.name}: {matched} matched / {len(resources)} total (shown={shown})")
    return 0


def cmd_erp_cat(args: argparse.Namespace) -> int:
    erp_path = resolve_asset_path(args.erp, args.game_dir)
    data, res_off, resources = parse_erp(erp_path)
    needle = args.resource.lower()
    matches = [r for r in resources if needle in r["name"].lower()]
    if not matches:
        print(f"No resource matching {args.resource!r} in {erp_path.name}")
        return 1
    for r in matches[: args.limit]:
        print(f"=== {r['name']} ({r['type']}) ===")
        for f in r["frags"]:
            blob = read_erp_fragment(data, res_off, f)
            print(f"--- fragment {f['tag']} ({len(blob)} bytes) ---")
            if args.strings or b"\x00" in blob[:256]:
                strs = extract_ascii_strings(blob, min_len=3)
                for s in strs[: args.max_lines]:
                    print(f"  {s}")
                if len(strs) > args.max_lines:
                    print(f"  ... ({len(strs) - args.max_lines} more strings)")
            else:
                text = blob[: args.max_bytes].decode("utf-8", "replace")
                print(text)
                if len(blob) > args.max_bytes:
                    print(f"... (truncated at {args.max_bytes}/{len(blob)} bytes)")
    return 0


def cmd_erp_grep(args: argparse.Namespace) -> int:
    erp_path = resolve_asset_path(args.erp, args.game_dir)
    data, res_off, resources = parse_erp(erp_path)
    pat = args.pattern.encode("utf-8").lower()
    rflt = args.filter.lower() if args.filter else None
    hits = 0
    for r in resources:
        if rflt and rflt not in r["name"].lower():
            continue
        for f in r["frags"]:
            blob = read_erp_fragment(data, res_off, f)
            idx = blob.lower().find(pat)
            if idx == -1:
                continue
            hits += 1
            if hits <= args.limit:
                lo = max(0, idx - 60)
                hi = min(len(blob), idx + len(pat) + 100)
                snippet = re.sub(rb"[\x00-\x1f]+", b" ", blob[lo:hi]).decode("utf-8", "replace")
                print(f"  {r['name']} [{f['tag']} @ +{idx}]: {snippet}")
    print(f"Matches for {args.pattern!r} in {erp_path.name}: {hits} (limit={args.limit})")
    return 0


def cmd_wwise_events(args: argparse.Namespace) -> int:
    sb_path = resolve_asset_path(r"audio\soundbanks\SoundbanksInfo.xml", args.game_dir)
    tree = ET.parse(sb_path)
    root = tree.getroot()

    file_map: dict[str, str] = {}
    for fnode in root.findall(".//StreamedFiles/File") + root.findall(".//IncludedMemoryFiles/File"):
        fid = fnode.attrib.get("Id")
        if fid and fid not in file_map:
            file_map[fid] = fnode.findtext("ShortName") or fnode.findtext("Path") or "?"

    needle = args.query.lower()
    hits = 0
    for bank in root.findall(".//SoundBanks/SoundBank"):
        bname = bank.findtext("ShortName") or bank.attrib.get("Id", "?")
        for ev in bank.findall(".//IncludedEvents/Event"):
            ename = ev.attrib.get("Name", "")
            eid = ev.attrib.get("Id", "")
            if needle not in ename.lower() and needle != eid.lower():
                continue
            hits += 1
            if hits > args.limit:
                continue
            print(f"[{bname}] {ename} (Id={eid} / 0x{int(eid):08X})" if eid.isdigit() else f"[{bname}] {ename} (Id={eid})")
            for st in ev.findall("./ActionSetState/ActionSetStateEntry"):
                print(f"    SetState: {st.attrib.get('Name')} (Id={st.attrib.get('Id')})")
            for sc in ev.findall(".//SwitchContainer"):
                sv = sc.find("SwitchValue")
                sv_name = sv.attrib.get("Name") if sv is not None else "?"
                mids = [m.attrib.get("Id", "") for m in sc.findall("./Media/File")]
                if mids:
                    sample = ", ".join(f"{m}:{file_map.get(m, '?')}" for m in mids[:4])
                    extra = f" (+{len(mids) - 4} more)" if len(mids) > 4 else ""
                    print(f"    Switch {sv_name}: {sample}{extra}")
            direct = [m.attrib.get("Id", "") for m in ev.findall("./IncludedMemoryFiles/File")]
            if direct:
                sample = ", ".join(f"{m}:{file_map.get(m, '?')}" for m in direct[:4])
                print(f"    IncludedMedia: {sample}")
    print(f"Wwise events matching {args.query!r}: {hits} (limit={args.limit})")
    return 0


def cmd_wwise_banks(args: argparse.Namespace) -> int:
    bmm_path = resolve_asset_path(r"audio\bank_memory_map.xml", args.game_dir)
    tree = ET.parse(bmm_path)
    root = tree.getroot()
    flt = args.filter.lower() if args.filter else None
    print(f"Bank memory map: {bmm_path}")
    shown = 0
    for mp in root.findall(".//BankPoolMap/Mapping"):
        bank = mp.attrib.get("bank") or mp.attrib.get("bundle") or "?"
        pool = mp.attrib.get("pool", "-")
        gs = mp.attrib.get("gamestate", "-")
        if flt and flt not in bank.lower() and flt not in pool.lower() and flt not in gs.lower():
            continue
        print(f"  {bank:24s} pool={pool:18s} gamestate={gs}")
        shown += 1
    print(f"({shown} bank mapping(s) shown)")
    return 0


def main() -> int:
    p = argparse.ArgumentParser(description="Offline GRID Legends asset & Wwise inspector.")
    p.add_argument("--game-dir", type=str, default=None, help="Override GRID Legends install directory")
    sub = p.add_subparsers(dest="cmd", required=True)

    p_list = sub.add_parser("erp-list", help="List resources inside an .erp archive")
    p_list.add_argument("erp", help="Path to .erp (absolute or relative to game dir)")
    p_list.add_argument("--filter", type=str, default=None, help="Case-insensitive substring filter on name/type")
    p_list.add_argument("--limit", type=int, default=50, help="Max entries to display (default: 50)")
    p_list.set_defaults(func=cmd_erp_list)

    p_cat = sub.add_parser("erp-cat", help="Decompress and print resource(s) from an .erp archive")
    p_cat.add_argument("erp", help="Path to .erp (absolute or relative to game dir)")
    p_cat.add_argument("resource", help="Case-insensitive substring matching resource name")
    p_cat.add_argument("--strings", action="store_true", help="Force ASCII string extraction (auto-enabled for binary/BXML)")
    p_cat.add_argument("--max-bytes", type=int, default=8192, help="Max text bytes per fragment (default: 8192)")
    p_cat.add_argument("--max-lines", type=int, default=80, help="Max extracted strings per binary fragment (default: 80)")
    p_cat.add_argument("--limit", type=int, default=3, help="Max matching resources to print (default: 3)")
    p_cat.set_defaults(func=cmd_erp_cat)

    p_grep = sub.add_parser("erp-grep", help="Search inside decompressed resources of an .erp archive")
    p_grep.add_argument("erp", help="Path to .erp (absolute or relative to game dir)")
    p_grep.add_argument("pattern", help="Case-insensitive text pattern to search")
    p_grep.add_argument("--filter", type=str, default=None, help="Optional substring filter on resource name")
    p_grep.add_argument("--limit", type=int, default=30, help="Max matches to display (default: 30)")
    p_grep.set_defaults(func=cmd_erp_grep)

    p_wev = sub.add_parser("wwise-events", help="Search Wwise SoundbanksInfo.xml events by name or numeric ID")
    p_wev.add_argument("query", help="Event name substring or numeric ID")
    p_wev.add_argument("--limit", type=int, default=20, help="Max events to display (default: 20)")
    p_wev.set_defaults(func=cmd_wwise_events)

    p_wbk = sub.add_parser("wwise-banks", help="List Wwise bank groups from audio/bank_memory_map.xml")
    p_wbk.add_argument("--filter", type=str, default=None, help="Optional substring filter on group or bank name")
    p_wbk.set_defaults(func=cmd_wwise_banks)

    args = p.parse_args()
    return args.func(args)


if __name__ == "__main__":
    raise SystemExit(main())
