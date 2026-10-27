#pragma once
#include <cstdint>
#include "CarMotionReadPolicy.hpp"

// Keep the 16 ms sensor schedule anchored to time rather than adding I2C work
// to every period. A missed period starts a fresh schedule, without catch-up reads.
constexpr uint32_t car_motion_sample_anchor(uint32_t now, uint32_t anchor, uint32_t period) {
    return now - anchor >= period ? now : anchor;
}

constexpr uint32_t car_motion_work_estimate(uint32_t previous, uint32_t elapsed) {
    if (!elapsed) return previous;
    const uint32_t bounded = elapsed > 100000 ? 100000 : elapsed;
    return (previous * 3 + bounded) / 4;
}

struct CarMotionPrediction {
    uint32_t index = 0, horizon_us = 0;
    int32_t steps = 0; // Frame-index direction, opposite to positive sensor rate.
};

// Predict a compressed input for the next pipeline turn, never a displayed
// angle. Reads overlap decoding, so target the slower stage's completion time.
// Do not add another display/sensor period: an excessively early future read
// would delay useful demand. Only sub-frame travel is promoted to one view.
constexpr CarMotionPrediction car_motion_predict(uint32_t target, uint32_t count,
                                                 int32_t rate_milli,
                                                 uint32_t read_us, uint32_t decode_us) {
    CarMotionPrediction result{target, 0, 0};
    if (!count || target >= count || !rate_milli) return result;
    const uint32_t work = read_us > decode_us ? read_us : decode_us;
    result.horizon_us = work > 100000 ? 100000 : work < 1000 ? 1000 : work;
    const int64_t speed = rate_milli < 0 ? -int64_t(rate_milli) : int64_t(rate_milli);
    uint32_t travel = static_cast<uint32_t>(speed * result.horizon_us / 1000000000);
    if (!travel) travel = 1;
    if (travel > count / 2) travel = count / 2;
    result.steps = rate_milli > 0 ? -static_cast<int32_t>(travel) : static_cast<int32_t>(travel);
    result.index = rate_milli > 0 ? (target + count - travel) % count : (target + travel) % count;
    return result;
}

// While decoding a lagging view, overlap the read of demand that already
// exists. A future prediction must not get the only free input slot first.
constexpr CarMotionPrediction car_motion_next_input(uint32_t decoding, uint32_t target,
                                                    uint32_t count, int32_t rate_milli,
                                                    uint32_t read_us, uint32_t decode_us) {
    if (car_motion_read_state(decoding, target, target, count, rate_milli) == 1)
        return {target, 0, 0};
    return car_motion_predict(target, count, rate_milli, read_us, decode_us);
}
