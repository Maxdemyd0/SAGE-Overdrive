#pragma once

#include <cmath>

namespace ra3_zoom {

constexpr float kMinMultiplier = 1.0f;
constexpr float kMaxMultiplier = 16.0f;

inline bool ValidMultiplier(float multiplier) {
    return std::isfinite(multiplier) &&
        multiplier >= kMinMultiplier && multiplier <= kMaxMultiplier;
}

inline float ValidateMultiplier(float multiplier, float fallback = 8.0f) {
    return ValidMultiplier(multiplier) ? multiplier : fallback;
}

inline bool ExtendCameraMaxHeight(float vanillaMax, float multiplier, float* result) {
    if (!result || !std::isfinite(vanillaMax) || vanillaMax <= 0.0f ||
        !ValidMultiplier(multiplier)) {
        return false;
    }

    const float extended = vanillaMax * multiplier;
    if (!std::isfinite(extended) || extended <= 0.0f || extended > 100000.0f) {
        return false;
    }

    *result = extended;
    return true;
}

inline bool ValidMinHeight(float requestedMin, float effectiveMax) {
    return std::isfinite(requestedMin) && requestedMin > 0.0f &&
        std::isfinite(effectiveMax) && effectiveMax > 0.0f &&
        requestedMin < effectiveMax;
}

inline bool ApplyCameraMinHeight(float vanillaMin, float requestedMin,
                                 float effectiveMax, float* result) {
    if (!result || !std::isfinite(vanillaMin) || vanillaMin <= 0.0f ||
        !ValidMinHeight(requestedMin, effectiveMax)) {
        return false;
    }
    *result = requestedMin;
    return true;
}

inline bool BytesMatch(const unsigned char* actual, const unsigned char* expected, unsigned size) {
    if (!actual || !expected || size == 0) return false;
    for (unsigned i = 0; i < size; ++i) {
        if (actual[i] != expected[i]) return false;
    }
    return true;
}

} // namespace ra3_zoom
