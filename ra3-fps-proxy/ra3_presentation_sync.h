#pragma once
#include <cstdint>

namespace ra3present {
constexpr uint32_t kIntervalDefault=0x00000000u;
constexpr uint32_t kIntervalOne=0x00000001u;
constexpr uint32_t kIntervalImmediate=0x80000000u;

// Select only the D3D9 presentation interval. Caller-owned swap, buffer,
// windowing and refresh-mode fields are intentionally outside this helper.
static inline bool SelectVsyncInterval(bool enabled,uint32_t supportedIntervals,
                                       uint32_t original,uint32_t* selected) {
    if(!selected)return false;
    *selected=original;
    if(!enabled || !(supportedIntervals&kIntervalOne))return false;
    *selected=kIntervalOne;
    return true;
}
}
