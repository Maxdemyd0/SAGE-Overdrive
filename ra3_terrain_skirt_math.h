#pragma once
#include <cmath>
#include <cstdint>

namespace ra3_terrain_skirt {
struct Bounds { float minX, minY, maxX, maxY; };

inline bool Valid(const Bounds& b, float extension) {
    return std::isfinite(b.minX) && std::isfinite(b.minY) &&
           std::isfinite(b.maxX) && std::isfinite(b.maxY) &&
           std::isfinite(extension) && b.minX < b.maxX && b.minY < b.maxY &&
           extension > 0.0f && extension <= 4096.0f;
}

// Extends only vertices exactly on the authored terrain rectangle. The mesh
// topology, heights, colors, UVs, and every interior vertex remain unchanged.
inline uint8_t ExtendBoundaryXY(float* x, float* y, const Bounds& b,
                                float extension, float tolerance) {
    if (!x || !y || !Valid(b, extension) || !std::isfinite(tolerance) || tolerance < 0.0f ||
        !std::isfinite(*x) || !std::isfinite(*y)) return 0;
    uint8_t mask = 0;
    if (std::fabs(*x - b.minX) <= tolerance) { *x -= extension; mask |= 1; }
    else if (std::fabs(*x - b.maxX) <= tolerance) { *x += extension; mask |= 2; }
    if (std::fabs(*y - b.minY) <= tolerance) { *y -= extension; mask |= 4; }
    else if (std::fabs(*y - b.maxY) <= tolerance) { *y += extension; mask |= 8; }
    return mask;
}
} // namespace ra3_terrain_skirt
