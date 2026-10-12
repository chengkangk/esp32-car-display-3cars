#pragma once
#include <cstdint>
#include <initializer_list>
// Signed arithmetic keeps both drag directions valid across frame zero.
constexpr uint32_t car_frame_step(uint32_t selected, int32_t frames, uint32_t count)
{
    if (!count) return 0;
    const int64_t next = static_cast<int64_t>(selected) - frames;
    return static_cast<uint32_t>((next % count + count) % count);
}
constexpr bool car_frame_boundary_tests()
{
    for (uint32_t start = 0; start < 720; ++start) {
        for (int32_t delta : {-1441, -720, -2, -1, 0, 1, 2, 720, 1441}) {
            const uint32_t moved = car_frame_step(start, delta, 720);
            if (moved >= 720 || car_frame_step(moved, -delta, 720) != start) return false;
        }
    }
    return car_frame_step(0, 1, 720) == 719 && car_frame_step(719, -1, 720) == 0 &&
           car_frame_step(0, INT32_MIN, 720) < 720 && car_frame_step(0, INT32_MAX, 720) < 720 &&
           car_frame_step(0, 0, 0) == 0;
}
static_assert(car_frame_boundary_tests(), "Bidirectional swipe and wrap regression");
