#pragma once
#include <cstdint>

// Classify an independently decoded view on the current directed arc.
// -1: obsolete/opposite; 0: not reached yet; 1: useful, already requested.
constexpr int car_motion_read_state(uint32_t shown, uint32_t candidate,
                                    uint32_t target, uint32_t count, int32_t rate) {
    if (!count || shown >= count || candidate >= count || target >= count || !rate || candidate == shown)
        return -1;
    const uint32_t progress = rate > 0 ? (shown + count - candidate) % count :
                                       (candidate + count - shown) % count;
    const uint32_t demand = rate > 0 ? (shown + count - target) % count :
                                     (target + count - shown) % count;
    if (progress > count / 2 || demand > count / 2) return -1;
    return progress <= demand ? 1 : 0;
}
constexpr uint32_t car_motion_read_progress(uint32_t shown, uint32_t candidate,
                                          uint32_t count, int32_t rate) {
    return rate > 0 ? (shown + count - candidate) % count : (candidate + count - shown) % count;
}
