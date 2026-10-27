#include "../components/CarDisplay/CarMotionTiming.hpp"
#include "../components/CarDisplay/CarMotionReadPolicy.hpp"
#include "../components/CarDisplay/CarMotionControl.hpp"
#include <climits>
#include <initializer_list>

constexpr bool sample_schedule_tests() {
    uint32_t anchor = 1000, now = anchor;
    // Variable 1..7 ms sensor work must not become part of every 16 ms period.
    for (uint32_t sample = 1; sample <= 1000; ++sample) {
        anchor = car_motion_sample_anchor(now, anchor, 16) + 16;
        if (anchor != 1000 + sample * 16) return false;
        now = anchor + 1 + sample % 7;
    }
    now = anchor + 40;
    if (car_motion_sample_anchor(now, anchor, 16) + 16 != now + 16) return false;
    // An exact missed deadline also waits a new period, instead of bursting.
    if (car_motion_sample_anchor(116, 100, 16) != 116) return false;
    if (car_motion_sample_anchor(0xfffffffc, 0xfffffff8, 16) != 0xfffffff8) return false;
    return car_motion_sample_anchor(12, 0xfffffff8, 16) == 12;
}
static_assert(sample_schedule_tests(), "Absolute sampling, bounded overrun recovery and tick wrap");

constexpr bool prediction_tests() {
    const auto low = car_motion_predict(100, 720, 8000, 30000, 17000);
    if (low.index != 99 || low.steps != -1 || low.horizon_us != 30000) return false;
    const auto read_bound = car_motion_predict(100, 720, 40000, 40000, 17000);
    if (read_bound.index != 99 || read_bound.steps != -1 || read_bound.horizon_us != 40000) return false;
    const auto decode_bound = car_motion_predict(100, 720, -40000, 17000, 40000);
    if (decode_bound.index != 101 || decode_bound.steps != 1) return false;
    if (car_motion_predict(0, 720, 80000, 84000, 1).index != 714) return false;
    if (car_motion_predict(719, 720, -80000, UINT_MAX, UINT_MAX).index != 7) return false;
    if (car_motion_predict(123, 720, 0, 40000, 40000).index != 123) return false;
    if (car_motion_predict(1, 0, 40000, 40000, 40000).steps != 0) return false;
    if (car_motion_predict(720, 720, 40000, 40000, 40000).steps != 0) return false;
    if (car_motion_predict(0, 720, INT_MIN, UINT_MAX, UINT_MAX).steps != 360) return false;
    for (uint32_t target = 0; target < 720; ++target) {
        for (const int32_t rate : {8000, -8000, 40000, -40000, 80000, -80000, 120000, -120000}) {
            const auto next = car_motion_predict(target, 720, rate, 33000, 18000);
            if (next.index >= 720 || !next.steps) return false;
            // Predictions stay future inputs until demand reaches that view.
            if (car_motion_read_state(target, next.index, target, 720, rate) != 0) return false;
            if (next.horizon_us > 100000) return false;
            const int64_t speed = rate > 0 ? rate : -int64_t(rate);
            const uint32_t due = static_cast<uint32_t>(speed * next.horizon_us / 1000000000);
            const uint32_t predicted = next.steps < 0 ? -next.steps : next.steps;
            // Outside sub-frame preparation, input must be useful by its
            // expected completion, rather than waiting an extra sensor period.
            if (due && predicted > due) return false;
        }
    }
    return true;
}
static_assert(prediction_tests(), "Read/decode horizon, no unnecessary future wait, bounds, directions and wrap points");

constexpr bool estimate_and_speed_tests() {
    if (car_motion_work_estimate(40000, 0) != 40000) return false;
    if (car_motion_work_estimate(40000, 20000) != 35000) return false;
    if (car_motion_work_estimate(40000, UINT_MAX) != 55000) return false;
    CarMotionControl control;
    control.reset(0, 720);
    if (control.speed(17) != 60 || control.speed(90) != 120) return false;
    // Speculation does not advance the controller or change its six-second turn.
    for (unsigned i = 0; i < 240; ++i) {
        const uint32_t target = control.advance(90, 0.025);
        (void)car_motion_next_input(target, target, 720, 120000, 33000, 18000);
    }
    return control.advance(0, 0.025) == 0;
}
static_assert(estimate_and_speed_tests(), "Bounded latency estimate and full control speed");

constexpr bool demand_before_prediction_tests() {
    for (uint32_t decoded = 0; decoded < 720; ++decoded) {
        for (const int32_t rate : {8000, -8000, 120000, -120000}) {
            for (uint32_t gap : {1u, 7u, 359u}) {
                const uint32_t target = rate > 0 ? (decoded + 720 - gap) % 720 : (decoded + gap) % 720;
                const auto next = car_motion_next_input(decoded, target, 720, rate, 40000, 17000);
                if (next.index != target || next.steps || next.horizon_us) return false;
            }
            const auto next = car_motion_next_input(decoded, decoded, 720, rate, 40000, 17000);
            if (next.index == decoded || !next.horizon_us) return false;
        }
    }
    return true;
}
static_assert(demand_before_prediction_tests(), "Demand already on the directed arc wins over speculative future input");
