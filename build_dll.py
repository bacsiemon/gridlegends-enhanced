#!/usr/bin/env python3
"""Build, export-verify, deploy, and restore the x64 C++ d3d12.dll GRID Legends mod."""

import argparse
import os
import pathlib
import shutil
import struct
import subprocess
import sys

from tools.common import (
    DEFAULT_GAME_DIR,
    EXPECTED_EXE_SHA256,
    EXPECTED_EXE_SIZE,
    is_clean_game_exe,
    sha256_file,
    to_host_path,
)

REPO_ROOT = pathlib.Path(__file__).resolve().parent
DLL_DIR = REPO_ROOT / "dll"
BUILD_DIR = DLL_DIR / "build"
DLL_OUT = BUILD_DIR / "d3d12.dll"
RELEASE_DLL = REPO_ROOT / "releases" / "d3d12.dll"

REQUIRED_EXPORTS: dict[int, str | None] = {
    99: None,
    100: "SetAppCompatStringPointer",
    101: "D3D12CreateDevice",
    102: "D3D12GetDebugInterface",
    103: "D3D12CoreCreateLayeredDevice",
    104: "D3D12CoreGetLayeredDeviceSize",
    105: "D3D12CoreRegisterLayers",
    106: "D3D12CreateRootSignatureDeserializer",
    107: "D3D12CreateVersionedRootSignatureDeserializer",
    108: "D3D12DeviceRemovedExtendedData",
    109: "D3D12EnableExperimentalFeatures",
    110: "D3D12GetInterface",
    111: "D3D12PIXEventsReplaceBlock",
    112: "D3D12PIXGetThreadInfo",
    113: "D3D12PIXNotifyWakeFromFenceSignal",
    114: "D3D12PIXReportCounter",
    115: "D3D12SerializeRootSignature",
    116: "D3D12SerializeVersionedRootSignature",
    117: "GetBehaviorValue",
}

VCVARS_CANDIDATES = [
    r"C:\Apps\Visual Studio\18\Community\VC\Auxiliary\Build\vcvarsall.bat",
    r"C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvarsall.bat",
    r"C:\Program Files\Microsoft Visual Studio\2022\Professional\VC\Auxiliary\Build\vcvarsall.bat",
    r"C:\Program Files\Microsoft Visual Studio\2022\Enterprise\VC\Auxiliary\Build\vcvarsall.bat",
    r"C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvarsall.bat",
]


def is_game_running() -> bool:
    ps = "powershell" if os.name == "nt" else "powershell.exe"
    out = subprocess.check_output(
        [ps, "-NoProfile", "-Command", "@(Get-Process -Name 'GridLegends' -ErrorAction SilentlyContinue).Count"],
        text=True,
    ).strip()
    return out != "0"


def find_vcvars() -> str:
    env_vcvars = os.environ.get("VCVARSALL", "").strip()
    if env_vcvars and os.path.exists(env_vcvars):
        return env_vcvars

    vswhere = pathlib.Path(os.environ.get("ProgramFiles(x86)", r"C:\Program Files (x86)")) / (
        r"Microsoft Visual Studio\Installer\vswhere.exe"
    )
    if vswhere.is_file():
        try:
            install_path = subprocess.check_output(
                [
                    str(vswhere),
                    "-latest",
                    "-products",
                    "*",
                    "-requires",
                    "Microsoft.VisualStudio.Component.VC.Tools.x86.x64",
                    "-property",
                    "installationPath",
                ],
                text=True,
            ).strip()
            if install_path:
                cand = pathlib.Path(install_path) / "VC" / "Auxiliary" / "Build" / "vcvarsall.bat"
                if cand.is_file():
                    return str(cand)
        except subprocess.SubprocessError:
            pass

    for cand in VCVARS_CANDIDATES:
        if os.path.exists(cand):
            return cand
    raise RuntimeError("Could not locate Visual Studio vcvarsall.bat (set VCVARSALL if installed elsewhere)")


def compile_dll(clean: bool = False) -> None:
    if clean and BUILD_DIR.exists():
        shutil.rmtree(BUILD_DIR)
    BUILD_DIR.mkdir(parents=True, exist_ok=True)
    vcvars = find_vcvars()
    vs_root = pathlib.Path(vcvars).parents[3]
    vs_cmake_bin = vs_root / "Common7" / "IDE" / "CommonExtensions" / "Microsoft" / "CMake" / "CMake" / "bin"
    vs_ninja_bin = vs_root / "Common7" / "IDE" / "CommonExtensions" / "Microsoft" / "CMake" / "Ninja"
    extra_path_entries = [str(p) for p in (vs_cmake_bin, vs_ninja_bin) if p.is_dir()]
    path_prefix = (";".join(extra_path_entries) + ";") if extra_path_entries else ""

    need_configure = not (BUILD_DIR / "build.ninja").exists()
    configure_cmd = (
        f'cmake -S "{REPO_ROOT}" -B "{BUILD_DIR}" -G Ninja '
        f'-DCMAKE_BUILD_TYPE=Release -DCMAKE_C_COMPILER=cl.exe -DCMAKE_CXX_COMPILER=cl.exe || exit /b 1\r\n'
        if need_configure
        else ""
    )

    bat_path = BUILD_DIR / "_build.bat"
    bat_content = (
        "@echo off\r\n"
        f'call "{vcvars}" x64 >nul || exit /b 1\r\n'
        f'set "PATH={path_prefix}%PATH%"\r\n'
        f"{configure_cmd}"
        f'cmake --build "{BUILD_DIR}" --target d3d12 || exit /b 1\r\n'
    )
    bat_path.write_text(bat_content, encoding="utf-8")
    print("Building d3d12.dll (x64 via CMake + Ninja)...")
    res = subprocess.run([str(bat_path)], cwd=str(BUILD_DIR), capture_output=True, text=True)
    if res.returncode != 0:
        print(res.stdout)
        print(res.stderr, file=sys.stderr)
        raise RuntimeError(f"Build failed with code {res.returncode}")
    elif res.stdout.strip():
        print(res.stdout.strip())


def check_exports(dll_path: pathlib.Path) -> list[tuple[int, str | None]]:
    b = dll_path.read_bytes()
    pe = struct.unpack_from("<I", b, 0x3C)[0]
    machine = struct.unpack_from("<H", b, pe + 4)[0]
    assert machine == 0x8664, f"Expected x64 PE32+ machine 0x8664, got {hex(machine)}"
    opt_magic = struct.unpack_from("<H", b, pe + 24)[0]
    assert opt_magic == 0x20B, f"Expected PE32+ optional header magic 0x20b, got {hex(opt_magic)}"

    # PE32+ Export Directory RVA is at OptionalHeader + 112 (pe + 24 + 112 = pe + 0x88)
    exp_rva, _ = struct.unpack_from("<II", b, pe + 0x88)
    num_sec = struct.unpack_from("<H", b, pe + 6)[0]
    opt_sz = struct.unpack_from("<H", b, pe + 20)[0]
    sec_off = pe + 24 + opt_sz
    secs = []
    for i in range(num_sec):
        vsz, rva, rawsz, rawoff = struct.unpack_from("<IIII", b, sec_off + i * 40 + 8)
        secs.append((rva, max(vsz, rawsz), rawoff))

    def r2o(r: int) -> int | None:
        for srva, sz, roff in secs:
            if srva <= r < srva + sz:
                return roff + (r - srva)
        return None

    eoff = r2o(exp_rva)
    assert eoff is not None, "Export directory RVA could not be mapped to file offset"
    base_ord, num_funcs, num_names, addr_funcs, addr_names, addr_ords = struct.unpack_from("<IIIIII", b, eoff + 16)
    names_map: dict[int, str] = {}
    for i in range(num_names):
        nrva = struct.unpack_from("<I", b, r2o(addr_names) + i * 4)[0]
        ord_idx = struct.unpack_from("<H", b, r2o(addr_ords) + i * 2)[0]
        noff = r2o(nrva)
        names_map[ord_idx] = b[noff : b.index(b"\x00", noff)].decode("ascii")

    exports: list[tuple[int, str | None]] = []
    for i in range(num_funcs):
        frva = struct.unpack_from("<I", b, r2o(addr_funcs) + i * 4)[0]
        if frva:
            exports.append((base_ord + i, names_map.get(i)))

    export_dict = dict(exports)
    for req_ord, req_name in REQUIRED_EXPORTS.items():
        assert req_ord in export_dict, f"Missing required d3d12 export ordinal @{req_ord} ({req_name})"
        if req_name is not None:
            assert export_dict[req_ord] == req_name, (
                f"Ordinal @{req_ord} exported as {export_dict[req_ord]!r}, expected {req_name!r}"
            )
    return exports


def main() -> int:
    default_game = pathlib.Path(to_host_path(DEFAULT_GAME_DIR))
    p = argparse.ArgumentParser(description="Build, verify, and deploy d3d12.dll mod for GRID Legends.")
    mode = p.add_mutually_exclusive_group()
    mode.add_argument("--stage", action="store_true", help="Build DLL and verify PE32+ exports (default)")
    mode.add_argument("--apply", action="store_true", help="Build, verify exports, and install d3d12.dll")
    mode.add_argument("--restore", action="store_true", help="Remove installed d3d12.dll and verify GridLegends.exe")
    mode.add_argument("--verify", action="store_true", help="Verify GridLegends.exe and d3d12.dll hashes")
    p.add_argument("--game-dir", default=str(default_game), help="Game directory containing GridLegends.exe")
    p.add_argument("--clean", action="store_true", help="Remove dll/build before configuring and building")
    args = p.parse_args()

    game_dir = pathlib.Path(args.game_dir)
    exe_path = game_dir / "GridLegends.exe"
    installed_dll = game_dir / "d3d12.dll"

    if args.verify:
        entries = [
            ("game_exe", exe_path),
            ("dll_built", DLL_OUT),
            ("dll_rel", RELEASE_DLL),
            ("dll_game", installed_dll),
        ]
        for lbl, fp in entries:
            if fp.exists():
                print(f"{lbl:10s}: size={fp.stat().st_size} sha256={sha256_file(fp)} ({fp})")
            else:
                print(f"{lbl:10s}: MISSING ({fp})")
        if exe_path.exists():
            ok = is_clean_game_exe(exe_path, check_hash=True)
            print(f"exe_clean : {'YES' if ok else 'DIFFERS FROM BASELINE'} (expected size={EXPECTED_EXE_SIZE})")
        return 0

    if args.restore:
        if is_game_running():
            print("Error: GridLegends.exe is currently running.", file=sys.stderr)
            return 1
        if installed_dll.exists():
            installed_dll.unlink()
            print(f"Removed {installed_dll}")
        else:
            print(f"No installed {installed_dll} found.")
        if is_clean_game_exe(exe_path, check_hash=True):
            print(f"Confirmed clean unmodified {exe_path} (sha256={EXPECTED_EXE_SHA256})")
            return 0
        print(f"Warning: {exe_path} differs from baseline hash/size (mod never edits GridLegends.exe).", file=sys.stderr)
        return 0

    compile_dll(clean=args.clean)
    exports = check_exports(DLL_OUT)
    print(f"Verified PE32+ exports ({len(exports)} ordinals present, @99..@117).")

    RELEASE_DLL.parent.mkdir(parents=True, exist_ok=True)
    shutil.copy2(DLL_OUT, RELEASE_DLL)
    print(f"Updated release {RELEASE_DLL}")

    if args.apply:
        if is_game_running():
            print("Error: GridLegends.exe is currently running. Close GRID Legends before --apply.", file=sys.stderr)
            return 1
        if not exe_path.is_file():
            print(f"Error: GridLegends.exe not found in {game_dir}.", file=sys.stderr)
            return 1
        shutil.copy2(DLL_OUT, installed_dll)
        print(f"Installed {installed_dll} ({installed_dll.stat().st_size} bytes, sha256={sha256_file(installed_dll)})")
    else:
        print(f"Staged {DLL_OUT} ({DLL_OUT.stat().st_size} bytes, sha256={sha256_file(DLL_OUT)})")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
