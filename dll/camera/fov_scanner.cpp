#include "camera/fov_scanner.h"
#include "config/settings.h"
#include "core/logger.h"

#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>

namespace glmod {
namespace {

bool SafeReadFloat(uintptr_t addr, float* outVal) {
    __try {
        *outVal = *reinterpret_cast<const float*>(addr);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool SafeReadI32(uintptr_t addr, int32_t* outVal) {
    __try {
        *outVal = *reinterpret_cast<const int32_t*>(addr);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool SafeReadU64(uintptr_t addr, uint64_t* outVal) {
    __try {
        *outVal = *reinterpret_cast<const uint64_t*>(addr);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool SafeCopyBytes(uintptr_t addr, void* dst, size_t len) {
    __try {
        std::memcpy(dst, reinterpret_cast<const void*>(addr), len);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool GetModuleBounds(HMODULE mod, uintptr_t* outBase, size_t* outSize) {
    if (!mod) return false;
    auto base = reinterpret_cast<uintptr_t>(mod);
    auto dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
    if (dos->e_magic != IMAGE_DOS_SIGNATURE) return false;
    auto nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(base + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE) return false;
    *outBase = base;
    *outSize = nt->OptionalHeader.SizeOfImage;
    return true;
}

bool IsReadableWritable(DWORD protect) {
    if (protect & (PAGE_GUARD | PAGE_NOACCESS)) return false;
    DWORD base = protect & 0xFF;
    return base == PAGE_READWRITE || base == PAGE_EXECUTE_READWRITE;
}

bool IsReadable(DWORD protect) {
    if (protect & (PAGE_GUARD | PAGE_NOACCESS)) return false;
    DWORD base = protect & 0xFF;
    return base == PAGE_READONLY || base == PAGE_READWRITE ||
           base == PAGE_WRITECOPY || base == PAGE_EXECUTE_READ ||
           base == PAGE_EXECUTE_READWRITE || base == PAGE_EXECUTE_WRITECOPY;
}

void ScanStaticPointersTo(uintptr_t targetAddr, uintptr_t exeBase, size_t exeSize, const char* tag) {
    constexpr uint64_t kMaxOffset = 0x2000;
    int hits = 0;

    uintptr_t cur = exeBase;
    uintptr_t end = exeBase + exeSize;
    MEMORY_BASIC_INFORMATION mbi{};
    while (cur < end && VirtualQuery(reinterpret_cast<LPCVOID>(cur), &mbi, sizeof(mbi)) == sizeof(mbi)) {
        uintptr_t regStart = reinterpret_cast<uintptr_t>(mbi.BaseAddress);
        uintptr_t regEnd = regStart + mbi.RegionSize;
        if (mbi.State == MEM_COMMIT && IsReadableWritable(mbi.Protect)) {
            uintptr_t scanStart = (regStart < exeBase) ? exeBase : regStart;
            uintptr_t scanEnd = (regEnd > end) ? end : regEnd;
            for (uintptr_t p = (scanStart + 7) & ~uintptr_t(7); p + 8 <= scanEnd; p += 8) {
                uint64_t ptrVal = 0;
                if (!SafeReadU64(p, &ptrVal)) break;
                if (ptrVal <= targetAddr && (targetAddr - ptrVal) <= kMaxOffset) {
                    uint64_t rva = p - exeBase;
                    uint64_t off = targetAddr - ptrVal;
                    LogInfo("  [%s PtrL1] [GridLegends.exe + 0x%llX] + 0x%llX -> 0x%llX",
                            tag,
                            static_cast<unsigned long long>(rva),
                            static_cast<unsigned long long>(off),
                            static_cast<unsigned long long>(targetAddr));
                    if (++hits >= 12) {
                        LogInfo("  [%s PtrL1] (truncated at 12 hits)", tag);
                        return;
                    }
                }
            }
        }
        if (regEnd <= cur) break;
        cur = regEnd;
    }
    if (hits == 0) {
        LogInfo("  [%s PtrL1] No direct 1-level static pointer in GridLegends.exe RW (off <= 0x2000).", tag);
    }
}

void ScanHeapPointersTo(uintptr_t targetAddr, uintptr_t exeBase, size_t exeSize,
                        uintptr_t selfBase, size_t selfSize, const char* label) {
    int hits = 0;
    SYSTEM_INFO si{};
    GetSystemInfo(&si);
    uintptr_t cur = reinterpret_cast<uintptr_t>(si.lpMinimumApplicationAddress);
    uintptr_t maxAddr = reinterpret_cast<uintptr_t>(si.lpMaximumApplicationAddress);

    MEMORY_BASIC_INFORMATION mbi{};
    while (cur < maxAddr && VirtualQuery(reinterpret_cast<LPCVOID>(cur), &mbi, sizeof(mbi)) == sizeof(mbi)) {
        uintptr_t regStart = reinterpret_cast<uintptr_t>(mbi.BaseAddress);
        uintptr_t regEnd = regStart + mbi.RegionSize;
        bool overlapsSelf = (selfSize > 0) && !(regEnd <= selfBase || regStart >= selfBase + selfSize);

        if (!overlapsSelf && mbi.State == MEM_COMMIT && IsReadableWritable(mbi.Protect)) {
            for (uintptr_t p = (regStart + 7) & ~uintptr_t(7); p + 8 <= regEnd; p += 8) {
                uint64_t val = 0;
                if (!SafeReadU64(p, &val)) break;
                if (val == targetAddr) {
                    // Check for nearby vtable pointer into GridLegends.exe within -0x40..0
                    uint64_t vtRva = 0;
                    int vtOff = 0;
                    for (int back = 0; back <= 0x40; back += 8) {
                        uint64_t cand = 0;
                        if (p >= static_cast<uintptr_t>(back) && SafeReadU64(p - back, &cand)) {
                            if (exeBase != 0 && cand >= exeBase && cand < exeBase + exeSize) {
                                vtRva = cand - exeBase;
                                vtOff = -back;
                                break;
                            }
                        }
                    }
                    LogInfo("    [Ref->%s] ptr@0x%llX (exeRel=%s) nearbyExePtr@%+d=0x%llX",
                            label,
                            static_cast<unsigned long long>(p),
                            (exeBase && p >= exeBase && p < exeBase + exeSize) ? "STATIC" : "HEAP",
                            vtOff,
                            static_cast<unsigned long long>(vtRva));
                    if (++hits >= 8) {
                        LogInfo("    [Ref->%s] (truncated at 8 hits)", label);
                        return;
                    }
                }
            }
        }
        if (regEnd <= cur) break;
        cur = regEnd;
    }
    if (hits == 0) {
        LogInfo("    [Ref->%s] No exact 64-bit RW pointer found.", label);
    }
}

void SearchPatternInMemory(const uint8_t* pattern, size_t patLen, const char* label,
                           uintptr_t exeBase, size_t exeSize,
                           uintptr_t selfBase, size_t selfSize,
                           bool findRefs) {
    int hits = 0;
    SYSTEM_INFO si{};
    GetSystemInfo(&si);
    uintptr_t cur = reinterpret_cast<uintptr_t>(si.lpMinimumApplicationAddress);
    uintptr_t maxAddr = reinterpret_cast<uintptr_t>(si.lpMaximumApplicationAddress);

    std::vector<uint8_t> chunk(256 * 1024);
    MEMORY_BASIC_INFORMATION mbi{};
    while (cur < maxAddr && VirtualQuery(reinterpret_cast<LPCVOID>(cur), &mbi, sizeof(mbi)) == sizeof(mbi)) {
        uintptr_t regStart = reinterpret_cast<uintptr_t>(mbi.BaseAddress);
        uintptr_t regEnd = regStart + mbi.RegionSize;
        bool overlapsSelf = (selfSize > 0) && !(regEnd <= selfBase || regStart >= selfBase + selfSize);

        if (!overlapsSelf && mbi.State == MEM_COMMIT && IsReadable(mbi.Protect) && mbi.RegionSize >= patLen) {
            for (uintptr_t off = regStart; off < regEnd; off += chunk.size() - patLen) {
                size_t toRead = static_cast<size_t>((regEnd - off < chunk.size()) ? (regEnd - off) : chunk.size());
                if (toRead < patLen) break;
                if (!SafeCopyBytes(off, chunk.data(), toRead)) break;

                for (size_t i = 0; i + patLen <= toRead; ++i) {
                    if (chunk[i] == pattern[0] && std::memcmp(chunk.data() + i, pattern, patLen) == 0) {
                        uintptr_t matchAddr = off + i;
                        // Extract a short printable snippet around match
                        char snippet[96]{};
                        size_t snipStart = (i >= 16) ? (i - 16) : 0;
                        size_t snipLen = (toRead - snipStart < 80) ? (toRead - snipStart) : 80;
                        size_t outIdx = 0;
                        for (size_t k = 0; k < snipLen && outIdx + 1 < sizeof(snippet); ++k) {
                            uint8_t ch = chunk[snipStart + k];
                            snippet[outIdx++] = (ch >= 32 && ch <= 126) ? static_cast<char>(ch) : '.';
                        }
                        snippet[outIdx] = '\0';

                        bool isStatic = (exeBase != 0 && matchAddr >= exeBase && matchAddr < exeBase + exeSize);
                        LogInfo("  [UI-Str:%s] addr=0x%llX (%s prot=0x%lX) \"%s\"",
                                label,
                                static_cast<unsigned long long>(matchAddr),
                                isStatic ? "EXE" : "HEAP/MOD",
                                mbi.Protect,
                                snippet);

                        if (findRefs && hits < 3) {
                            // Also walk backward to start of NUL-terminated string if within 64 bytes
                            uintptr_t strStart = matchAddr;
                            for (size_t b = 1; b <= 64 && b <= i; ++b) {
                                if (chunk[i - b] == 0) {
                                    strStart = off + (i - b + 1);
                                    break;
                                }
                            }
                            ScanHeapPointersTo(strStart, exeBase, exeSize, selfBase, selfSize, label);
                        }

                        if (++hits >= 10) {
                            LogInfo("  [UI-Str:%s] (truncated at 10 hits)", label);
                            return;
                        }
                        i += patLen - 1;
                    }
                }
            }
        }
        if (regEnd <= cur) break;
        cur = regEnd;
    }
    if (hits == 0) {
        LogInfo("  [UI-Str:%s] 0 matches.", label);
    }
}

} // namespace

void FovScanner::ResetFovScan() {
    m_fovStep = 0;
    m_fovCandidates.clear();
    LogInfo("[FovScan] Reset to step 0.");
}

void FovScanner::ResetCamScan() {
    m_camStep = 0;
    m_camCandidates.clear();
    LogInfo("[CamScan] Reset to step 0.");
}

uintptr_t FovScanner::RunNextFovStep(uintptr_t selfModuleBase, size_t selfModuleSize) {
    const auto& cfg = GetSettings();
    if (!cfg.scannerEnabled || cfg.scannerSequence.empty()) {
        LogWarn("[FovScan] Disabled or empty sequence.");
        return 0;
    }

    size_t idx = (m_fovStep < cfg.scannerSequence.size()) ? m_fovStep : (cfg.scannerSequence.size() - 1);
    float target = cfg.scannerSequence[idx];
    float tol = cfg.scannerTolerance;

    if (m_fovStep == 0) {
        m_fovCandidates.clear();
        LogInfo("[FovScan] Step 1: full RW float scan for %.4f (tol=%.5f)...", target, tol);

        SYSTEM_INFO si{};
        GetSystemInfo(&si);
        uintptr_t cur = reinterpret_cast<uintptr_t>(si.lpMinimumApplicationAddress);
        uintptr_t maxAddr = reinterpret_cast<uintptr_t>(si.lpMaximumApplicationAddress);

        MEMORY_BASIC_INFORMATION mbi{};
        while (cur < maxAddr && VirtualQuery(reinterpret_cast<LPCVOID>(cur), &mbi, sizeof(mbi)) == sizeof(mbi)) {
            uintptr_t regStart = reinterpret_cast<uintptr_t>(mbi.BaseAddress);
            uintptr_t regEnd = regStart + mbi.RegionSize;
            bool overlapsSelf = (selfModuleSize > 0) &&
                                !(regEnd <= selfModuleBase || regStart >= selfModuleBase + selfModuleSize);

            if (!overlapsSelf && mbi.State == MEM_COMMIT && IsReadableWritable(mbi.Protect)) {
                for (uintptr_t addr = (regStart + 3) & ~uintptr_t(3); addr + 4 <= regEnd; addr += 4) {
                    float v = 0.0f;
                    if (!SafeReadFloat(addr, &v)) break;
                    if (std::fabs(v - target) <= tol) {
                        m_fovCandidates.push_back(addr);
                    }
                }
            }
            if (regEnd <= cur) break;
            cur = regEnd;
        }
        LogInfo("[FovScan] Step 1 complete: %zu candidates matched %.4f.", m_fovCandidates.size(), target);
    } else {
        LogInfo("[FovScan] Step %zu: refining %zu candidates for %.4f...", m_fovStep + 1, m_fovCandidates.size(), target);
        std::vector<uintptr_t> next;
        next.reserve(m_fovCandidates.size() / 4 + 16);
        for (uintptr_t addr : m_fovCandidates) {
            float v = 0.0f;
            if (SafeReadFloat(addr, &v) && std::fabs(v - target) <= tol) {
                next.push_back(addr);
            }
        }
        m_fovCandidates.swap(next);
        LogInfo("[FovScan] Step %zu complete: %zu candidates remain.", m_fovStep + 1, m_fovCandidates.size());
    }

    ++m_fovStep;

    if (!m_fovCandidates.empty() && m_fovCandidates.size() <= 12) {
        DumpFovCandidates();
    }

    if (m_fovCandidates.size() == 1) {
        LogInfo("[FovScan] ISOLATED SINGLE FOV ADDRESS: 0x%llX",
                static_cast<unsigned long long>(m_fovCandidates[0]));
        return m_fovCandidates[0];
    }
    return 0;
}

void FovScanner::DumpFovCandidates() {
    uintptr_t exeBase = 0;
    size_t exeSize = 0;
    GetModuleBounds(GetModuleHandleW(nullptr), &exeBase, &exeSize);

    LogInfo("[FovScan] Dumping %zu candidate(s) (exeBase=0x%llX):",
            m_fovCandidates.size(),
            static_cast<unsigned long long>(exeBase));

    for (size_t i = 0; i < m_fovCandidates.size(); ++i) {
        uintptr_t addr = m_fovCandidates[i];
        float val = 0.0f;
        SafeReadFloat(addr, &val);

        if (exeBase != 0 && addr >= exeBase && addr < exeBase + exeSize) {
            LogInfo("  [%zu] STATIC: GridLegends.exe + 0x%llX (addr=0x%llX, val=%.4f)",
                    i,
                    static_cast<unsigned long long>(addr - exeBase),
                    static_cast<unsigned long long>(addr),
                    val);
        } else {
            MEMORY_BASIC_INFORMATION mbi{};
            VirtualQuery(reinterpret_cast<LPCVOID>(addr), &mbi, sizeof(mbi));
            LogInfo("  [%zu] HEAP/DYN: 0x%llX (allocBase=0x%llX, regionSize=0x%zX, val=%.4f)",
                    i,
                    static_cast<unsigned long long>(addr),
                    static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(mbi.AllocationBase)),
                    mbi.RegionSize,
                    val);
        }

        char ctx[512]{};
        int pos = std::snprintf(ctx, sizeof(ctx), "      floats(-0x20..+0x20):");
        for (int off = -32; off <= 32 && pos < static_cast<int>(sizeof(ctx)) - 24; off += 4) {
            float nv = 0.0f;
            if (SafeReadFloat(addr + off, &nv)) {
                pos += std::snprintf(ctx + pos, sizeof(ctx) - pos, " [%+d]=%.3f", off, nv);
            }
        }
        LogInfo("%s", ctx);

        if (exeBase != 0 && !(addr >= exeBase && addr < exeBase + exeSize)) {
            ScanStaticPointersTo(addr, exeBase, exeSize, "FovScan");
        }
    }
}

uintptr_t FovScanner::RunNextCamStep(uintptr_t selfModuleBase, size_t selfModuleSize) {
    const auto& cfg = GetSettings();
    if (!cfg.scannerEnabled) {
        LogWarn("[CamScan] Disabled in INI.");
        return 0;
    }

    constexpr size_t kMaxInitialCandidates = 12'000'000;

    if (m_camStep == 0) {
        m_camCandidates.clear();
        LogInfo("[CamScan] Step 1 (Cam A): scanning RW int32 in [1..10]...");

        SYSTEM_INFO si{};
        GetSystemInfo(&si);
        uintptr_t cur = reinterpret_cast<uintptr_t>(si.lpMinimumApplicationAddress);
        uintptr_t maxAddr = reinterpret_cast<uintptr_t>(si.lpMaximumApplicationAddress);

        MEMORY_BASIC_INFORMATION mbi{};
        bool capped = false;
        while (cur < maxAddr && !capped && VirtualQuery(reinterpret_cast<LPCVOID>(cur), &mbi, sizeof(mbi)) == sizeof(mbi)) {
            uintptr_t regStart = reinterpret_cast<uintptr_t>(mbi.BaseAddress);
            uintptr_t regEnd = regStart + mbi.RegionSize;
            bool overlapsSelf = (selfModuleSize > 0) &&
                                !(regEnd <= selfModuleBase || regStart >= selfModuleBase + selfModuleSize);

            if (!overlapsSelf && mbi.State == MEM_COMMIT && IsReadableWritable(mbi.Protect)) {
                for (uintptr_t addr = (regStart + 3) & ~uintptr_t(3); addr + 4 <= regEnd; addr += 4) {
                    int32_t v = 0;
                    if (!SafeReadI32(addr, &v)) break;
                    if (v >= 1 && v <= 10) {
                        m_camCandidates.push_back({addr, v, v});
                        if (m_camCandidates.size() >= kMaxInitialCandidates) {
                            capped = true;
                            break;
                        }
                    }
                }
            }
            if (regEnd <= cur) break;
            cur = regEnd;
        }
        LogInfo("[CamScan] Step 1 complete: %zu candidates%s. Switch to Cam B and press F11.",
                m_camCandidates.size(), capped ? " (capped)" : "");
    } else if (m_camStep == 1 || m_camStep == 2) {
        const char* camLabel = (m_camStep == 1) ? "Cam B" : "Cam C";
        LogInfo("[CamScan] Step %zu (%s): filtering %zu candidates for changed int32 in [0..10]...",
                m_camStep + 1, camLabel, m_camCandidates.size());
        std::vector<CamCandidate> next;
        next.reserve(m_camCandidates.size() / 16 + 64);
        for (const auto& c : m_camCandidates) {
            int32_t v = 0;
            if (SafeReadI32(c.addr, &v) && v >= 0 && v <= 10 && v != c.prevVal && v != c.firstVal) {
                next.push_back({c.addr, c.firstVal, v});
            }
        }
        m_camCandidates.swap(next);
        LogInfo("[CamScan] Step %zu complete: %zu candidates remain. %s",
                m_camStep + 1,
                m_camCandidates.size(),
                (m_camStep == 1) ? "Switch to Cam C and press F11." : "Switch BACK to Cam A and press F11.");
    } else {
        LogInfo("[CamScan] Step %zu (Back to Cam A): filtering %zu candidates for val == firstVal...",
                m_camStep + 1, m_camCandidates.size());
        std::vector<CamCandidate> next;
        next.reserve(m_camCandidates.size() / 4 + 16);
        for (const auto& c : m_camCandidates) {
            int32_t v = 0;
            if (SafeReadI32(c.addr, &v) && v == c.firstVal) {
                next.push_back({c.addr, c.firstVal, v});
            }
        }
        m_camCandidates.swap(next);
        LogInfo("[CamScan] Step %zu complete: %zu candidates remain.", m_camStep + 1, m_camCandidates.size());
    }

    ++m_camStep;

    if (!m_camCandidates.empty() && m_camCandidates.size() <= 24) {
        DumpCamCandidates();
    }

    if (m_camCandidates.size() == 1) {
        LogInfo("[CamScan] ISOLATED SINGLE CAMERA ID ADDRESS: 0x%llX (val=%d)",
                static_cast<unsigned long long>(m_camCandidates[0].addr),
                m_camCandidates[0].prevVal);
        return m_camCandidates[0].addr;
    }
    return 0;
}

void FovScanner::DumpCamCandidates() {
    uintptr_t exeBase = 0;
    size_t exeSize = 0;
    GetModuleBounds(GetModuleHandleW(nullptr), &exeBase, &exeSize);

    LogInfo("[CamScan] Dumping %zu camera-ID candidate(s) (exeBase=0x%llX):",
            m_camCandidates.size(),
            static_cast<unsigned long long>(exeBase));

    for (size_t i = 0; i < m_camCandidates.size(); ++i) {
        const auto& c = m_camCandidates[i];
        bool isStatic = (exeBase != 0 && c.addr >= exeBase && c.addr < exeBase + exeSize);
        if (isStatic) {
            LogInfo("  [%zu] STATIC: GridLegends.exe + 0x%llX (first=%d cur=%d)",
                    i,
                    static_cast<unsigned long long>(c.addr - exeBase),
                    c.firstVal,
                    c.prevVal);
        } else {
            LogInfo("  [%zu] HEAP: 0x%llX (first=%d cur=%d)",
                    i,
                    static_cast<unsigned long long>(c.addr),
                    c.firstVal,
                    c.prevVal);
        }

        // Check nearby floats (+-0x100) that look like FOV (degrees 30..120 or radians 0.45..2.1)
        char fctx[512]{};
        int pos = std::snprintf(fctx, sizeof(fctx), "      fov-like floats(+-0x80):");
        int fhits = 0;
        for (int off = -128; off <= 128 && pos < static_cast<int>(sizeof(fctx)) - 28; off += 4) {
            if (off == 0) continue;
            float fv = 0.0f;
            if (SafeReadFloat(c.addr + off, &fv) && std::isfinite(fv)) {
                if ((fv >= 35.0f && fv <= 115.0f) || (fv >= 0.45f && fv <= 1.85f)) {
                    pos += std::snprintf(fctx + pos, sizeof(fctx) - pos, " [%+d]=%.3f", off, fv);
                    if (++fhits >= 10) break;
                }
            }
        }
        if (fhits > 0) {
            LogInfo("%s", fctx);
        }

        if (!isStatic && exeBase != 0 && i < 8) {
            ScanStaticPointersTo(c.addr, exeBase, exeSize, "CamScan");
        }
    }
}

void FovScanner::RunOptionsUiProbe(uintptr_t selfModuleBase, size_t selfModuleSize) {
    uintptr_t exeBase = 0;
    size_t exeSize = 0;
    GetModuleBounds(GetModuleHandleW(nullptr), &exeBase, &exeSize);

    LogInfo("=== [UiProbe] Starting Options -> Gameplay memory probe (exeBase=0x%llX) ===",
            static_cast<unsigned long long>(exeBase));

    const char* asciiTerms[] = {
        "Field of View",
        "Driver Head Camera",
        "main_menu_options_gameplay_screen",
        "FIELD OF VIEW",
    };
    for (const char* term : asciiTerms) {
        SearchPatternInMemory(
            reinterpret_cast<const uint8_t*>(term),
            std::strlen(term),
            term,
            exeBase,
            exeSize,
            selfModuleBase,
            selfModuleSize,
            true
        );
    }

    // UTF-16LE probe for "Field of View"
    const wchar_t wideTerm[] = L"Field of View";
    SearchPatternInMemory(
        reinterpret_cast<const uint8_t*>(wideTerm),
        (sizeof(wideTerm) - sizeof(wchar_t)),
        "UTF16:Field of View",
        exeBase,
        exeSize,
        selfModuleBase,
        selfModuleSize,
        true
    );

    LogInfo("=== [UiProbe] Complete ===");
}

} // namespace glmod
