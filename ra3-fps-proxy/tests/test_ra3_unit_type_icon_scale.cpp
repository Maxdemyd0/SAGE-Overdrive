#include "../ra3_unit_type_icon_scale_math.h"

#include <algorithm>
#include <cassert>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>

static void MakeQuad(unsigned char* out, float left, float top, float right, float bottom,
                     float u0, float v0, float u1, float v1) {
    struct Vertex { float x, y, z; uint32_t color; float u, v; };
    const Vertex points[6] = {
        {left, top, 0.0f, 0xffffffffu, u0, v0},
        {right, top, 0.0f, 0xffffffffu, u1, v0},
        {right, bottom, 0.0f, 0xffffffffu, u1, v1},
        {left, top, 0.0f, 0xffffffffu, u0, v0},
        {right, bottom, 0.0f, 0xffffffffu, u1, v1},
        {left, bottom, 0.0f, 0xffffffffu, u0, v1},
    };
    std::memcpy(out, points, sizeof(points));
}

int main() {
    using namespace ra3_unit_type_icon;
    constexpr float vanilla = 550.0f;
    assert(ScaleForCameraHeight(350.0f, vanilla) == 1.0f);
    assert(ScaleForCameraHeight(550.0f, vanilla) == 1.0f);
    assert(std::abs(ScaleForCameraHeight(825.0f, vanilla) - 0.85f) < 1.0e-6f);
    assert(std::abs(ScaleForCameraHeight(1100.0f, vanilla) - 0.70f) < 1.0e-6f);
    assert(std::abs(ScaleForCameraHeight(2200.0f, vanilla) - 0.35f) < 1.0e-6f);
    assert(std::abs(ScaleForCameraHeight(4400.0f, vanilla) - 0.20f) < 1.0e-6f);
    assert(std::abs(ScaleForCameraHeight(5734.0f, vanilla) - 0.20f) < 1.0e-6f);
    assert(ScaleForCameraHeight(0.0f, vanilla) == 1.0f);
    assert(ScaleForCameraHeight(std::numeric_limits<float>::quiet_NaN(), vanilla) == 1.0f);
    assert(ScaleForCameraHeight(1100.0f, std::numeric_limits<float>::infinity()) == 1.0f);

    unsigned char backingBytes[144]{};
    MakeQuad(backingBytes, 100.0f, 200.0f, 136.9053955f, 245.1066284f,
             0.78125f, 0.78125f, 0.88671875f, 0.91015625f);
    float* backing = reinterpret_cast<float*>(backingBytes);
    assert(MatchAtlasQuad(backing, sizeof(backingBytes)) == Layer::Backing);
    uint32_t colorBefore = 0;
    std::memcpy(&colorBefore, backingBytes + 12, sizeof(colorBefore));
    unsigned char originalBacking[sizeof(backingBytes)];
    std::memcpy(originalBacking, backingBytes, sizeof(backingBytes));
    assert(ScaleAtlasQuad(backing, sizeof(backingBytes), 0.70f, Layer::Backing));
    float minX = backing[0], maxX = backing[0], minY = backing[1], maxY = backing[1];
    for (std::size_t i = 1; i < 6; ++i) {
        minX = std::min(minX, backing[i * 6]);
        maxX = std::max(maxX, backing[i * 6]);
        minY = std::min(minY, backing[i * 6 + 1]);
        maxY = std::max(maxY, backing[i * 6 + 1]);
    }
    assert(std::abs((maxX - minX) - 36.9053955f * 0.70f) < 1.0e-4f);
    assert(std::abs((maxY - minY) - 45.1066284f * 0.70f) < 1.0e-4f);
    uint32_t colorAfter = 0;
    std::memcpy(&colorAfter, backingBytes + 12, sizeof(colorAfter));
    assert(colorAfter == colorBefore);
    for (std::size_t i = 0; i < 6; ++i) {
        // Z, packed diffuse/alpha, and U/V remain byte-for-byte identical.
        assert(std::memcmp(backingBytes + i * 24 + 8, originalBacking + i * 24 + 8, 16) == 0);
    }

    unsigned char rifleBytes[144]{};
    MakeQuad(rifleBytes, 101.367f, 201.367f, 138.2723955f, 246.4736284f,
             0.0078125f, 0.265625f, 0.203125f, 0.515625f);
    float* rifle = reinterpret_cast<float*>(rifleBytes);
    assert(MatchAtlasQuad(rifle, sizeof(rifleBytes)) == Layer::Rifle);
    const float rifleCenterX = (101.367f + 138.2723955f) * 0.5f;
    const float rifleCenterY = (201.367f + 246.4736284f) * 0.5f;
    assert(ScaleAtlasQuad(rifle, sizeof(rifleBytes), 0.70f, Layer::Rifle));
    assert(std::abs((rifle[0] + rifle[6] + rifle[12] + rifle[18] + rifle[24] + rifle[30]) / 6.0f - rifleCenterX) < 1.0e-4f);
    assert(std::abs((rifle[1] + rifle[7] + rifle[13] + rifle[19] + rifle[25] + rifle[31]) / 6.0f - rifleCenterY) < 1.0e-4f);
    const float backingCenterX = (backing[0] + backing[6] + backing[12] + backing[18] + backing[24] + backing[30]) / 6.0f;
    const float backingCenterY = (backing[1] + backing[7] + backing[13] + backing[19] + backing[25] + backing[31]) / 6.0f;
    const float scaledCenterX = (rifle[0] + rifle[6] + rifle[12] + rifle[18] + rifle[24] + rifle[30]) / 6.0f;
    const float scaledCenterY = (rifle[1] + rifle[7] + rifle[13] + rifle[19] + rifle[25] + rifle[31]) / 6.0f;
    // The two independently anchored layers keep their measured offset while
    // each visible quad shrinks in its own coordinate space.
    assert(std::abs((scaledCenterX - backingCenterX) - 1.367f) < 1.0e-3f);
    assert(std::abs((scaledCenterY - backingCenterY) - 1.367f) < 1.0e-3f);

    // Runtime uploads may use projected/normalized coordinates rather than
    // pixel units. The UV identity must still match at very small dimensions.
    unsigned char projectedBytes[144]{};
    MakeQuad(projectedBytes, -0.20f, 0.10f, -0.18f, 0.13f,
             0.78125f, 0.78125f, 0.88671875f, 0.91015625f);
    float* projected = reinterpret_cast<float*>(projectedBytes);
    assert(MatchAtlasQuad(projected, sizeof(projectedBytes)) == Layer::Backing);
    assert(ScaleAtlasQuad(projected, sizeof(projectedBytes), 0.70f, Layer::Backing));
    assert(std::abs((projected[6] - projected[0]) - 0.014f) < 1.0e-6f);
    assert(std::abs((projected[13] - projected[1]) - 0.021f) < 1.0e-6f);

    unsigned char unrelatedBytes[144]{};
    MakeQuad(unrelatedBytes, 0.0f, 0.0f, 25.0f, 32.0f, 0.1f, 0.2f, 0.3f, 0.4f);
    float* unrelated = reinterpret_cast<float*>(unrelatedBytes);
    assert(MatchAtlasQuad(unrelated, sizeof(unrelatedBytes)) == Layer::None);
    assert(!ScaleQuadXY(unrelated, sizeof(unrelatedBytes), 0.0f));
    assert(MatchAtlasQuad(backing, sizeof(backingBytes) - 1) == Layer::None);
}
