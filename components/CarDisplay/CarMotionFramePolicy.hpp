#pragma once
#include <cstdint>

constexpr bool car_motion_frame_allowed(uint32_t shown, uint32_t candidate,
                                         uint32_t count, int32_t rate_milli) {
    if (!count || shown >= count || candidate >= count) return false;
    if (candidate == shown) return true;
    if (!rate_milli) return false;
    const uint32_t forward = (candidate + count - shown) % count;
    // Positive sensor rate decrements the frame index (established direction).
    return rate_milli > 0 ? forward > count / 2 : forward <= count / 2;
}
