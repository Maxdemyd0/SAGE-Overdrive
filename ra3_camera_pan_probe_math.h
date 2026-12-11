#pragma once

#include <cmath>
#include <cstddef>
#include <cstdint>

namespace ra3_camera_pan_probe {

inline constexpr uint8_t kTransformCommitSignature[9] = {
    0x8B, 0x44, 0x24, 0x04, 0xD9, 0x00, 0x56, 0x8B, 0xF1
};

inline bool BytesMatch(const uint8_t* expected, const uint8_t* actual, size_t size) {
    if (!expected || !actual || size == 0) return false;
    for (size_t i = 0; i < size; ++i) if (expected[i] != actual[i]) return false;
    return true;
}

inline bool ManagerVtableMatches(uintptr_t actual) {
    return actual == 0x00C15568;
}

enum class Source : uint8_t { Unknown = 0, Edge = 1, Drag = 2, ControllerAggregate = 3 };

struct Vec3 {
    double x = 0.0;
    double y = 0.0;
    double z = 0.0;
};

inline Source SourceFromReturnAddress(uintptr_t address) {
    switch (address) {
    case 0x00A59BD7: return Source::Edge;
    case 0x00A598EC: return Source::Drag;
    case 0x00A56485: return Source::ControllerAggregate;
    default: return Source::Unknown;
    }
}

inline Vec3 Difference(Vec3 after, Vec3 before) {
    return {after.x - before.x, after.y - before.y, after.z - before.z};
}

inline double Length(Vec3 value) {
    return std::sqrt(value.x * value.x + value.y * value.y + value.z * value.z);
}

inline double UnitsPerSecond(Vec3 displacement, double elapsedSeconds) {
    return elapsedSeconds > 0.0 ? Length(displacement) / elapsedSeconds : 0.0;
}

inline double HeightScale(double scale40, double scale2710) {
    return scale40 * scale40 * scale2710;
}

inline double RequestedWorldMagnitude(double cameraRelativeX, double cameraRelativeY,
                                      double heightScale) {
    // Camera Move transforms (x, 1-y, 0) through its orientation basis.
    // For the orthonormal camera basis, rotation preserves this magnitude.
    return std::hypot(cameraRelativeX, 1.0 - cameraRelativeY) * heightScale;
}

inline bool IsNonzeroVector(double x, double y, double epsilon = 1e-6) {
    return std::isfinite(x) && std::isfinite(y) && (std::abs(x) > epsilon || std::abs(y) > epsilon);
}

inline bool IsEdgeCandidate(int x, int y, int width, int height, int band = 3) {
    if (width <= band * 2 || height <= band * 2 || band <= 0) return false;
    return x < band || y < band || x >= width - band || y >= height - band;
}

} // namespace ra3_camera_pan_probe
