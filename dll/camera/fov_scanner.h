#pragma once

#include <cstdint>
#include <vector>

namespace glmod {

class FovScanner {
public:
    void Reset();
    // Runs next scan step using settings.scannerSequence.
    // Returns discovered live address if narrowed to 1 candidate, otherwise 0.
    uintptr_t RunNextStep(uintptr_t selfModuleBase, size_t selfModuleSize);

    size_t GetStepIndex() const { return m_stepIndex; }
    size_t GetCandidateCount() const { return m_candidates.size(); }

private:
    void DumpCandidatesAndPointers(uintptr_t selfModuleBase, size_t selfModuleSize);

    size_t m_stepIndex = 0;
    std::vector<uintptr_t> m_candidates;
};

} // namespace glmod
