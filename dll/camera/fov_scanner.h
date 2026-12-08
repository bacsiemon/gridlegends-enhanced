#pragma once

#include <cstdint>
#include <vector>

namespace glmod {

struct CamCandidate {
    uintptr_t addr = 0;
    int32_t firstVal = 0;
    int32_t prevVal = 0;
};

class FovScanner {
public:
    void ResetFovScan();
    void ResetCamScan();

    // Probe 1 (F10): Step through settings.scannerSequence (e.g. 0.65 -> 0.55 -> 0.75 -> 0.85).
    // Returns discovered live address if narrowed to 1 candidate, otherwise 0.
    uintptr_t RunNextFovStep(uintptr_t selfModuleBase, size_t selfModuleSize);

    // Probe 2 (F11): Track an int32 camera ID (1..10 on step 1, changing on steps 2 & 3,
    // returning to step-1 value on step 4). Logs candidates, nearby float FOVs, and L1 pointers.
    uintptr_t RunNextCamStep(uintptr_t selfModuleBase, size_t selfModuleSize);

    // Probe 3 (F12): Search process memory for "Field of View" / "Driver Head Camera" /
    // "main_menu_options_gameplay_screen" strings and heap/data pointers referencing them.
    void RunOptionsUiProbe(uintptr_t selfModuleBase, size_t selfModuleSize);

    size_t GetFovCandidateCount() const { return m_fovCandidates.size(); }
    size_t GetCamCandidateCount() const { return m_camCandidates.size(); }

private:
    void DumpFovCandidates();
    void DumpCamCandidates();

    size_t m_fovStep = 0;
    std::vector<uintptr_t> m_fovCandidates;

    size_t m_camStep = 0;
    std::vector<CamCandidate> m_camCandidates;
};

} // namespace glmod
