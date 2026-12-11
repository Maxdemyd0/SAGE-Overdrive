#pragma once
#include <cmath>

namespace ra3_zoom_pan {

// Camera-manager displacement is approximately proportional to 1/H^2, while
// perspective screen displacement adds another 1/H factor. Normalize RMB drag
// in screen space across both sides of the vanilla maximum using (H/Href)^3.
// The small floor protects against corrupt/near-zero values; RA3's configured
// 175..4400 range stays above it at the verified 550-unit reference.
inline float Correction(float cameraHeight, float referenceHeight, float maxScale) {
    if (!std::isfinite(cameraHeight) || !std::isfinite(referenceHeight) ||
        !std::isfinite(maxScale) || cameraHeight <= 0.0f ||
        referenceHeight <= 0.0f || maxScale < 1.0f) return 1.0f;
    const double ratio = static_cast<double>(cameraHeight) / referenceHeight;
    const double candidate = ratio * ratio * ratio;
    if (!std::isfinite(candidate)) return maxScale;
    const double bounded = candidate < 0.01 ? 0.01 : candidate;
    return static_cast<float>(bounded < maxScale ? bounded : maxScale);
}

inline bool IsSafeConfiguredCap(float value) {
    return std::isfinite(value) && value >= 1.0f && value <= 512.0f;
}

inline bool IsSafeSpeedScale(float value) {
    return std::isfinite(value) && value >= 0.5f && value <= 4.0f;
}

inline float CombineCorrection(float zoomCorrection, float speedScale) {
    if (!std::isfinite(zoomCorrection) || zoomCorrection < 0.01f ||
        !IsSafeSpeedScale(speedScale)) return 1.0f;
    const double combined = static_cast<double>(zoomCorrection) * speedScale;
    return std::isfinite(combined) ? static_cast<float>(combined) : 1.0f;
}

} // namespace ra3_zoom_pan
