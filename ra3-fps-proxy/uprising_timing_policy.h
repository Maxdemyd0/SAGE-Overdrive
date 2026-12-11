#pragma once

#include <cstdint>

namespace uprising_timing {

inline int PhaseArgumentBucket(int phase) {
    return phase >= 0 && phase < 8 ? phase : -1;
}

inline bool FastModeAllowed(bool isUprising, int presetHz, bool logicalClockValidated) {
    return !isUprising || presetHz <= 30 || logicalClockValidated;
}

inline uint32_t UnsignedFrameDelta(uint32_t current, uint32_t previous) {
    return current - previous;
}

inline bool RateHz(uint64_t count, uint64_t elapsedQpc, uint64_t qpcFrequency, double* outHz) {
    if (!outHz || elapsedQpc == 0 || qpcFrequency == 0) {
        return false;
    }
    *outHz = static_cast<double>(count) * static_cast<double>(qpcFrequency) /
        static_cast<double>(elapsedQpc);
    return true;
}

} // namespace uprising_timing
