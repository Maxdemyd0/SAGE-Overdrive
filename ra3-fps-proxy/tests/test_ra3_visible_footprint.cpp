#include "../ra3_visible_footprint_math.h"

#include <cassert>
#include <cmath>
#include <cstdio>
#include <limits>

int main() {
    using ra3_visible_footprint::FindFirstValidFraction;
    using ra3_visible_footprint::Lerp;
    using ra3_visible_footprint::Point2;

    float fraction = -1.0f;
    const Point2 start{0.0f, 2.0f};
    const Point2 center{8.0f, 2.0f};
    const auto inside = [](Point2 p) { return p.x >= 5.0f && p.x <= 9.0f; };
    assert(FindFirstValidFraction(start, center, inside, &fraction, 8));
    assert(std::fabs(fraction - 0.625f) < 0.0001f);
    Point2 corrected = Lerp(start, center, fraction);
    assert(inside(corrected));

    fraction = -1.0f;
    const auto alreadyInside = [](Point2 p) { return p.x >= 0.0f; };
    assert(FindFirstValidFraction(Point2{1.0f, 0.0f}, center, alreadyInside, &fraction));
    assert(fraction == 0.0f);

    const auto neverInside = [](Point2) { return false; };
    assert(!FindFirstValidFraction(start, center, neverInside, &fraction, 8));
    assert(!FindFirstValidFraction(start, center, inside, nullptr, 8));
    assert(!FindFirstValidFraction(start, center, inside, &fraction, 0));
    assert(!FindFirstValidFraction(Point2{std::numeric_limits<float>::quiet_NaN(), 0.0f},
                                   center, inside, &fraction));

    std::puts("RA3 visible-footprint math tests: PASS");
    return 0;
}
