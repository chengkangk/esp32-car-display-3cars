#include "../components/CarDisplay/CarAutoSchedule.hpp"
#include "../components/CarDisplay/CarViewControl.hpp"

static_assert(car_auto_period_update(40000, 34507, 13685) == 38626, "Observed overlapping work budget");
static_assert(car_auto_period_update(40000, 0, 0) == 40000, "No sample preserves estimate");
static_assert(car_auto_ahead_steps(720, 53333, 40000, 1) == 2, "First future display position");
static_assert(car_auto_ahead_steps(720, -53333, 40000, 2) == 4, "Reverse prediction uses speed magnitude");
static_assert(car_auto_ahead_steps(720, 53333, 40000, 3) == 6, "Third future display position");
static_assert(car_auto_ahead_steps(720, 0, 40000, 1) == 0, "Paused auto predicts nothing");
static_assert(car_auto_prediction_period(34507, 40000) == 40000, "Use panel cadence when slower than preparation");
static_assert(car_auto_due(5, 0xfffffff0U), "Deadline handles clock wrap");
static_assert(car_auto_next_deadline(125, 40, 40) == 165, "Late work does not cause catch-up bursts");

constexpr bool rotation_rate_is_preserved() {
    uint32_t selected = 0, remainder = 0, pending = 0, deadline = 40, requests = 0;
    // 13.5 seconds is not divisible by 16 ms; include the exact final tick.
    uint32_t previous = 0;
    for (uint32_t now = 16; now <= 13504; now += 16) {
        const uint32_t current = now > 13500 ? 13500 : now;
        const uint64_t total = static_cast<uint64_t>(current - previous) * 720 + remainder;
        pending = (pending + static_cast<uint32_t>(total / 13500)) % 720;
        remainder = static_cast<uint32_t>(total % 13500);
        if (pending && car_auto_due(current, deadline)) {
            selected = car_frame_step(selected, static_cast<int32_t>(pending), 720);
            pending = 0; ++requests;
            deadline = car_auto_next_deadline(current, deadline, 40);
        }
        previous = current;
        if (current == 13500) break;
    }
    return car_frame_step(selected, static_cast<int32_t>(pending), 720) == 0 &&
           remainder == 0 && requests > 300 && requests < 380;
}
static_assert(rotation_rate_is_preserved(), "One revolution in 13.5 seconds without catch-up bursts");
