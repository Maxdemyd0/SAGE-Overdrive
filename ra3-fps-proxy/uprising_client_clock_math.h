#pragma once
#include <cstdint>

namespace uprising_timing {
// The whole controller phase-state machine runs at native driver cadence.
// No phase number is changed and no executed group is shortened.
struct NativeCoreClock {
    uintptr_t owner = 0;
    int64_t last = 0, remainder = 0;
    bool initialized = false;
};
inline bool CoreDue(NativeCoreClock& c, uintptr_t owner, int64_t now,
                    int64_t frequency, bool* reset) {
    *reset = false;
    if (!owner || frequency <= 0 || frequency > INT64_MAX / 60) return false;
    if (!c.initialized || c.owner != owner) {
        c = {owner, now, 0, true}; *reset = true; return true;
    }
    const int64_t dt = now - c.last; c.last = now;
    if (dt < 0 || dt > frequency / 4) {
        c.remainder = 0; *reset = true; return true;
    }
    c.remainder += dt * 30;
    if (c.remainder < frequency) return false;
    // A missed deadline never becomes an unbounded burst of phase work.
    c.remainder %= frequency;
    return true;
}
}
