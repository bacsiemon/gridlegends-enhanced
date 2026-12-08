#include "camera/fov_scanner.h"
#include "config/settings.h"
#include "core/logger.h"

#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include <cmath>
#include <cstdio>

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

bool SafeReadU64(uintptr_t addr, uint64_t* outVal) {
    __try {
        *outVal = *reinterpret_cast<const uint64_t*>(addr);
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

void ScanStaticPointersTo(uintptr_t targetAddr, uintptr_t exeBase, size_t exeSize) {
    constexpr int64_t kMaxOffset = 0x2000;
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
                if (ptrVal <= targetAddr && (targetAddr - ptrVal) <= static_cast<uint64_t>(kMaxOffset)) {
                    uint64_t rva = p - exeBase;
                    uint64_t off = targetAddr - ptrVal;
                    LogInfo("  [PtrScan L1] [GridLegends.exe + 0x%llX] + 0x%llX -> 0x%llX",
                            static_cast<unsigned long long>(rva),
                            static_cast<unsigned long long>(off),
                            static_cast<unsigned long long>(targetAddr));
                    if (++hits >= 16) {
                        LogInfo("  [PtrScan L1] (truncated at 16 hits)");
                        return;
                    }
                }
            }
        }
        if (regEnd <= cur) break;
        cur = regEnd;
    }
    if (hits == 0) {
        LogInfo("  [PtrScan L1] No direct 1-level static pointer in GridLegends.exe RW sections (offset <= 0x2000).");
    }
}

} // namespace

void FovScanner::Reset() {
    m_stepIndex = 0;
    m_candidates.clear();
    LogInfo("[Scanner] Reset to step 0.");
}

uintptr_t FovScanner::RunNextStep(uintptr_t selfModuleBase, size_t selfModuleSize) {
    const auto& cfg = GetSettings();
    if (!cfg.scannerEnabled) {
        LogWarn("[Scanner] Disabled in INI.");
        return 0;
    }
    if (cfg.scannerSequence.empty()) {
        LogWarn("[Scanner] Empty scan sequence.");
        return 0;
    }

    size_t idx = (m_stepIndex < cfg.scannerSequence.size()) ? m_stepIndex : (cfg.scannerSequence.size() - 1);
    float target = cfg.scannerSequence[idx];
    float tol = cfg.scannerTolerance;

    if (m_stepIndex == 0) {
        m_candidates.clear();
        LogInfo("[Scanner] Step 1: full RW float scan for %.4f (tol=%.5f)...", target, tol);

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
                        m_candidates.push_back(addr);
                    }
                }
            }
            if (regEnd <= cur) break;
            cur = regEnd;
        }
        LogInfo("[Scanner] Step 1 complete: %zu candidates matched %.4f.", m_candidates.size(), target);
    } else {
        LogInfo("[Scanner] Step %zu: refining %zu candidates for %.4f...", m_stepIndex + 1, m_candidates.size(), target);
        std::vector<uintptr_t> next;
        next.reserve(m_candidates.size() / 4 + 16);
        for (uintptr_t addr : m_candidates) {
            float v = 0.0f;
            if (SafeReadFloat(addr, &v) && std::fabs(v - target) <= tol) {
                next.push_back(addr);
            }
        }
        m_candidates.swap(next);
        LogInfo("[Scanner] Step %zu complete: %zu candidates remain.", m_stepIndex + 1, m_candidates.size());
    }

    ++m_stepIndex;

    if (!m_candidates.empty() && m_candidates.size() <= 8) {
        DumpCandidatesAndPointers(selfModuleBase, selfModuleSize);
    }

    if (m_candidates.size() == 1) {
        LogInfo("[Scanner] ISOLATED SINGLE FOV ADDRESS: 0x%llX",
                static_cast<unsigned long long>(m_candidates[0]));
        return m_candidates[0];
    }
    return 0;
}

void FovScanner::DumpCandidatesAndPointers(uintptr_t /*selfModuleBase*/, size_t /*selfModuleSize*/) {
    uintptr_t exeBase = 0;
    size_t exeSize = 0;
    GetModuleBounds(GetModuleHandleW(nullptr), &exeBase, &exeSize);

    LogInfo("[Scanner] Dumping %zu candidate(s) (GridLegends.exe base=0x%llX size=0x%zX):",
            m_candidates.size(),
            static_cast<unsigned long long>(exeBase),
            exeSize);

    for (size_t i = 0; i < m_candidates.size(); ++i) {
        uintptr_t addr = m_candidates[i];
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
            LogInfo("  [%zu] HEAP/DYN: 0x%llX (allocBase=0x%llX, regionSize=0x%zX, type=0x%lX, val=%.4f)",
                    i,
                    static_cast<unsigned long long>(addr),
                    static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(mbi.AllocationBase)),
                    mbi.RegionSize,
                    mbi.Type,
                    val);
        }

        // Dump surrounding +-16 bytes as floats for context
        char ctx[256]{};
        int pos = std::snprintf(ctx, sizeof(ctx), "      neighbors(-0x10..+0x10):");
        for (int off = -16; off <= 16; off += 4) {
            float nv = 0.0f;
            if (SafeReadFloat(addr + off, &nv)) {
                pos += std::snprintf(ctx + pos, sizeof(ctx) - pos, " [%+d]=%.3f", off, nv);
            }
        }
        LogInfo("%s", ctx);

        if (exeBase != 0 && !(addr >= exeBase && addr < exeBase + exeSize)) {
            ScanStaticPointersTo(addr, exeBase, exeSize);
        }
    }
}

} // namespace glmod
