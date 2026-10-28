#pragma once
#include <cstdint>

constexpr uint32_t CAR_AUTO_REVOLUTION_MS = 13500;

// GUI-only virtual drag: signed Touch deltas, no read/presentation scheduling.
// Integer remainder preserves speed across irregular GUI ticks.
class CarAutoControl {
public:
    constexpr void reset(uint32_t now) { tick = now; remainder = 0; }
    constexpr int32_t advance(uint32_t now, uint32_t count, int direction) {
        const uint32_t elapsed = now - tick;
        tick = now;
        if (!count || !direction) { remainder = 0; return 0; }
        const uint64_t total = uint64_t(elapsed) * count + remainder;
        remainder = static_cast<uint32_t>(total % CAR_AUTO_REVOLUTION_MS);
        const int32_t steps = static_cast<int32_t>((total / CAR_AUTO_REVOLUTION_MS) % count);
        return direction < 0 ? -steps : steps;
    }
private:
    uint32_t tick = 0, remainder = 0;
};
