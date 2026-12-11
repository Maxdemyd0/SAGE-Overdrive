#include "../ra3_terrain_skirt_math.h"
#include <cassert>
#include <cmath>
#include <cstdio>
#include <limits>

int main() {
    using namespace ra3_terrain_skirt;
    const Bounds b{-100.0f, -80.0f, 100.0f, 80.0f};
    float x = 100.0f, y = 20.0f;
    assert(ExtendBoundaryXY(&x, &y, b, 160.0f, 0.001f) == 2);
    assert(x == 260.0f && y == 20.0f);
    x = -100.0f; y = -80.0f;
    assert(ExtendBoundaryXY(&x, &y, b, 80.0f, 0.001f) == 5);
    assert(x == -180.0f && y == -160.0f);
    x = 0.0f; y = 0.0f;
    assert(ExtendBoundaryXY(&x, &y, b, 160.0f, 0.001f) == 0);
    assert(x == 0.0f && y == 0.0f);
    x = 99.0f; y = 0.0f;
    assert(ExtendBoundaryXY(&x, &y, b, 160.0f, 0.001f) == 0);
    const float nan = std::numeric_limits<float>::quiet_NaN();
    x = nan; y = 0.0f;
    assert(ExtendBoundaryXY(&x, &y, b, 160.0f, 0.001f) == 0);
    x = 100.0f; y = 0.0f;
    assert(ExtendBoundaryXY(&x, &y, b, std::numeric_limits<float>::infinity(), 0.001f) == 0);
    assert(!Valid(Bounds{0,0,0,1}, 4.0f));
    assert(!Valid(b, 5000.0f));
    std::puts("RA3 terrain-only edge skirt math tests: PASS");
}
