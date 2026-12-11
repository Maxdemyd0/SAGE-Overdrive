#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>

namespace ra3_unit_type_icon {

enum class Layer {
    None,
    Backing,
    Rifle
};

inline float ScaleForCameraHeight(float cameraHeight, float vanillaMaxHeight,
                                  float scaleAtTwoX = 0.70f) {
    if (!std::isfinite(cameraHeight) || !std::isfinite(vanillaMaxHeight) ||
        !std::isfinite(scaleAtTwoX) || cameraHeight <= 0.0f ||
        vanillaMaxHeight <= 0.0f || scaleAtTwoX <= 0.0f || scaleAtTwoX > 1.0f) {
        return 1.0f;
    }
    if (cameraHeight <= vanillaMaxHeight) {
        return 1.0f;
    }
    const float zoomRatio = cameraHeight / vanillaMaxHeight;
    if (zoomRatio <= 2.0f) {
        return 1.0f - (1.0f - scaleAtTwoX) * (zoomRatio - 1.0f);
    }
    // After 2x, keep the marker's size from growing relative to the world as
    // camera distance continues increasing. A 20% floor keeps it readable at
    // the largest supported zoom while still shrinking the 8x marker to 20%.
    return (std::max)(0.20f, scaleAtTwoX * 2.0f / zoomRatio);
}

inline bool Near(float a, float b) {
    return std::isfinite(a) && std::abs(a - b) <= 1.0e-5f;
}

// These are the exact UV rectangles from the paired RA3 1.13 D3D9 captures.
inline Layer MatchAtlasQuad(const float* vertices, std::size_t bytes, std::size_t stride = 24) {
    if (!vertices || stride < 24 || bytes != stride * 6) {
        return Layer::None;
    }
    float minU = 1.0f, minV = 1.0f, maxU = 0.0f, maxV = 0.0f;
    for (std::size_t i = 0; i < 6; ++i) {
        const auto* v = reinterpret_cast<const float*>(
            reinterpret_cast<const unsigned char*>(vertices) + i * stride);
        if (!std::isfinite(v[4]) || !std::isfinite(v[5])) {
            return Layer::None;
        }
        if (!std::isfinite(v[0]) || !std::isfinite(v[1])) return Layer::None;
        minU = std::min(minU, v[4]);
        maxU = std::max(maxU, v[4]);
        minV = std::min(minV, v[5]);
        maxV = std::max(maxV, v[5]);
    }
    // Match on the exact atlas UV rectangles, not the vertex-coordinate size.
    // The D3D9 capture proves these are screen-space quads, but their upload
    // coordinates can be in a transformed/projection space that varies with
    // resolution and camera state. A pixel-size gate silently missed them.
    if (Near(minU, 0.78125f) && Near(maxU, 0.88671875f) &&
        Near(minV, 0.78125f) && Near(maxV, 0.91015625f)) {
        return Layer::Backing;
    }
    if (Near(minU, 0.0078125f) && Near(maxU, 0.203125f) &&
        Near(minV, 0.265625f) && Near(maxV, 0.515625f)) {
        return Layer::Rifle;
    }
    return Layer::None;
}

inline bool ScaleQuadXY(float* vertices, std::size_t bytes, float scale, std::size_t stride = 24) {
    if (!vertices || bytes != stride * 6 || stride < 24 ||
        !std::isfinite(scale) || scale <= 0.0f || scale > 1.0f) {
        return false;
    }
    float minX = 0.0f, maxX = 0.0f, minY = 0.0f, maxY = 0.0f;
    for (std::size_t i = 0; i < 6; ++i) {
        auto* v = reinterpret_cast<float*>(reinterpret_cast<unsigned char*>(vertices) + i * stride);
        if (!std::isfinite(v[0]) || !std::isfinite(v[1])) {
            return false;
        }
        if (i == 0) {
            minX = maxX = v[0];
            minY = maxY = v[1];
        } else {
            minX = std::min(minX, v[0]);
            maxX = std::max(maxX, v[0]);
            minY = std::min(minY, v[1]);
            maxY = std::max(maxY, v[1]);
        }
    }
    const float centerX = (minX + maxX) * 0.5f;
    const float centerY = (minY + maxY) * 0.5f;
    for (std::size_t i = 0; i < 6; ++i) {
        auto* v = reinterpret_cast<float*>(reinterpret_cast<unsigned char*>(vertices) + i * stride);
        v[0] = centerX + (v[0] - centerX) * scale;
        v[1] = centerY + (v[1] - centerY) * scale;
    }
    return true;
}

// Each marker layer is uploaded as a separate six-vertex quad. Scale each
// around its own vertex-space center: this works for either pixel coordinates
// or projected coordinates and retains each layer's anchor and UV alignment.
inline bool ScaleAtlasQuad(float* vertices, std::size_t bytes, float scale,
                           Layer layer, std::size_t stride = 24) {
    if (layer != Layer::Backing && layer != Layer::Rifle) return false;
    return ScaleQuadXY(vertices, bytes, scale, stride);
}

} // namespace ra3_unit_type_icon
