#pragma once

#include <cmath>

namespace ra3_visible_footprint {

struct Point2 {
    float x;
    float y;
};

inline bool IsFinitePoint(Point2 point) {
    return std::isfinite(point.x) && std::isfinite(point.y);
}

inline Point2 Lerp(Point2 from, Point2 toward, float fraction) {
    return Point2{
        from.x + (toward.x - from.x) * fraction,
        from.y + (toward.y - from.y) * fraction
    };
}

template <typename Predicate>
inline bool FindFirstValidFraction(Point2 from, Point2 toward,
                                   Predicate isValid,
                                   float* fractionOut,
                                   unsigned steps = 16) {
    if (!fractionOut || !steps ||
        !IsFinitePoint(from) || !IsFinitePoint(toward)) {
        return false;
    }
    if (isValid(from)) {
        *fractionOut = 0.0f;
        return true;
    }
    for (unsigned i = 1; i <= steps; ++i) {
        const float t = static_cast<float>(i) / static_cast<float>(steps);
        const Point2 candidate = Lerp(from, toward, t);
        if (isValid(candidate)) {
            *fractionOut = t;
            return true;
        }
    }
    return false;
}

} // namespace ra3_visible_footprint
