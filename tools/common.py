import hashlib
import os
import pathlib
import re

EXPECTED_EXE_SIZE = 438845000
EXPECTED_EXE_SHA256 = "46e0f90113df2358772798ca11a93d69f09354a871157c8bb02320cdcb53e0b1"


def to_host_path(win_path: str) -> str:
    """Convert a Windows path to a WSL /mnt/<drive> path when running inside POSIX/WSL."""
    if os.name == "nt":
        return win_path
    m = re.match(r"^([A-Za-z]):[\\/](.*)$", win_path)
    if m:
        drive, rest = m.group(1).lower(), m.group(2).replace("\\", "/")
        return f"/mnt/{drive}/{rest}"
    return win_path.replace("\\", "/")


def sha256_file(path: os.PathLike | str) -> str:
    h = hashlib.sha256()
    with open(path, "rb") as f:
        while chunk := f.read(1024 * 1024):
            h.update(chunk)
    return h.hexdigest()


def is_clean_game_exe(path: os.PathLike | str, check_hash: bool = True) -> bool:
    p = pathlib.Path(path)
    if not p.is_file() or p.stat().st_size != EXPECTED_EXE_SIZE:
        return False
    if not check_hash:
        return True
    return sha256_file(p) == EXPECTED_EXE_SHA256


def resolve_default_game_dir() -> str:
    """Resolve the GRID Legends installation folder from GRIDLEGENDS_GAME_DIR or common paths."""
    env_dir = os.environ.get("GRIDLEGENDS_GAME_DIR", "").strip()
    if env_dir:
        return env_dir
    candidates = [
        r"D:\Games\Legit Games\GridLegends",
        r"C:\Program Files (x86)\Steam\steamapps\common\GRID Legends",
        r"C:\Program Files\EA Games\GRID Legends",
        r"D:\SteamLibrary\steamapps\common\GRID Legends",
        r"E:\SteamLibrary\steamapps\common\GRID Legends",
    ]
    for candidate in candidates:
        host_dir = to_host_path(candidate)
        if os.path.isfile(os.path.join(host_dir, "GridLegends.exe")):
            return candidate
    return candidates[0]


DEFAULT_GAME_DIR = resolve_default_game_dir()
