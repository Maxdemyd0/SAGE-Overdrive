#include "../ra3_zoom_pan_math.h"
#include <algorithm>
#include <cassert>
#include <cmath>
#include <limits>

int main() {
    using ra3_zoom_pan::Correction;
    using ra3_zoom_pan::CombineCorrection;
    constexpr float reference = 550.0f;
    const float heights[] = {175.0f, 350.0f, 550.0f, 1100.0f, 2200.0f, 4400.0f};
    for (float height : heights) {
        const float expected = std::pow(height / reference, 3.0f);
        const float scale = Correction(height, reference, 512.0f);
        assert(std::abs(scale - expected) < 1.0e-5f * std::max(1.0f, expected));
        const float projectedTraversal = CombineCorrection(scale, 2.0f) *
            std::pow(reference / height, 3.0f);
        assert(std::abs(projectedTraversal - 2.0f) < 1.0e-4f);
    }
    assert(Correction(8800.0f, reference, 512.0f) == 512.0f);
    assert(Correction(0.0f, reference, 512.0f) == 1.0f);
    assert(Correction(std::numeric_limits<float>::quiet_NaN(), reference, 512.0f) == 1.0f);
    assert(Correction(1100.0f, reference, std::numeric_limits<float>::infinity()) == 1.0f);
    assert(ra3_zoom_pan::IsSafeConfiguredCap(512.0f));
    assert(!ra3_zoom_pan::IsSafeConfiguredCap(512.1f));
    assert(!ra3_zoom_pan::IsSafeConfiguredCap(0.5f));
    assert(!ra3_zoom_pan::IsSafeConfiguredCap(std::numeric_limits<float>::quiet_NaN()));
    assert(ra3_zoom_pan::IsSafeSpeedScale(2.0f));
    assert(!ra3_zoom_pan::IsSafeSpeedScale(0.0f));
    assert(!ra3_zoom_pan::IsSafeSpeedScale(4.01f));
    assert(!ra3_zoom_pan::IsSafeSpeedScale(std::numeric_limits<float>::infinity()));
    assert(CombineCorrection(1.0f, 2.0f) == 2.0f);
    assert(CombineCorrection(8.0f, 2.0f) == 16.0f);
    assert(CombineCorrection(Correction(175.0f, reference, 512.0f), 2.0f) > 0.0f);
    assert(CombineCorrection(std::numeric_limits<float>::quiet_NaN(), 2.0f) == 1.0f);
    assert(CombineCorrection(8.0f, 8.0f) == 1.0f);
}
