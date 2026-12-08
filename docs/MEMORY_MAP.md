# GRID Legends Memory Map

## Target Binary Baseline
- **Executable:** `GridLegends.exe` (x64 `PE32+`, ASLR enabled)
- **Size:** `438,845,000` bytes
- **SHA-256:** `46e0f90113df2358772798ca11a93d69f09354a871157c8bb02320cdcb53e0b1`
- **Protection:** Denuvo Anti-Tamper + EA Activation (`Core/Activation64.dll`, `dbdata.dll`). No kernel anti-cheat.

### Static PE Sections (Disk Image)
| Section | Virtual Address | Raw Size | Notes |
|---|---|---|---|
| `.udata` | `0x00001000` | `0x01273E00` | Unpacked/runtime code & data region |
| `.rdata` | `0x01275000` | `0x00794000` | Read-only data |
| `.srdata` | `0x01A09000` | `0x0004DE00` | Secondary read-only data |
| `.xdata` | `0x02558000` | `0x18685200` | Denuvo VM / encrypted payload (~409 MB) |
| `.data2` | `0x1ABDE000` | `0x00017200` | Runtime data |
| `.code` | `0x1AC09000` | `0x000F7800` | Loader / stub code |

*(Because `GridLegends.exe` uses ASLR and Denuvo, all runtime offsets must be recorded as RVAs relative to `GetModuleHandleW(nullptr)` or via pointer chains / D3D12 COM hooks.)*

## Discovered Camera & FOV Addresses
- **FOV Slider Scale Float (`float`)**: *Pending first in-game discovery pass (`F10` scanner).*
  - Known value mapping: in-game slider `65` → `0.65f`, `55` → `0.55f`, `75` → `0.75f`, `85` → `0.85f`.
  - Static base RVA: `TBD`
  - Pointer chain: `TBD`
  - Neighboring struct fields: `TBD`
