#pragma once

#include <cmath>

// The RA3 fast-client profiles share one logical-clock architecture. The
// selected preset is only the outer/client target; it must not change the
// 15-Hz logical clock.
static inline bool IsRa3FastClientPreset(int preset) {
    return preset == 60 || preset == 120 || preset == 144;
}

static inline bool IsSupportedPresentationRate(float hz) {
    return std::isfinite(hz) && hz >= 40.0f && hz <= 240.0f;
}

static inline float NominalRateScale(float nominalHz, float actualHz) {
    if (!std::isfinite(nominalHz) || !std::isfinite(actualHz) ||
        nominalHz <= 0.0f || actualHz <= 0.0f) return 1.0f;
    return nominalHz / actualHz;
}

static inline float ModelAnimationRateScale(float clientHz) {
    return std::isfinite(clientHz) && clientHz >= 30.0f && clientHz <= 240.0f
        ? 30.0f / clientHz : 0.5f;
}
