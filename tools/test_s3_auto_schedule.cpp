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
static_assert(car_auto_view(100, 0, 13500, 720, 1) == 100, "Exact revolution retains speed");
static_assert(car_auto_view(0, 0, 64, 720, -1) == 717, "Reverse uses the same timeline phase");
static_assert(car_auto_view(719, 0xfffffff0U, 48, 720, 1) == 2, "Timeline crosses clock and view wrap");
static_assert(car_auto_cadence(0, 40000) == 48, "Initial cadence has headroom");
static_assert(car_auto_cadence(48, 48500) == 64, "Read pressure expands cadence");
static_assert(car_auto_cadence(64, 16000) == 64, "Fast samples cannot drain prepared buffer");
static_assert(car_auto_recover_cadence(80, 40000, 15) == 80, "Transient buffering cannot accelerate playback");
static_assert(car_auto_recover_cadence(80, 40000, 16) == 64, "Sustained buffered headroom recovers one cadence step");
static_assert(car_auto_recover_cadence(48, 48500, 16) == 48, "Recovery never ignores the work budget");
static_assert(car_auto_prepare_deadline(63, 64, 48) == 64, "Keep an imminent prepared deadline");
static_assert(car_auto_prepare_deadline(208, 64, 48) == 256, "Skip missed slots without changing phase");
static_assert(car_auto_prepare_deadline(5, 0xfffffff0U, 48) == 32, "Deadline skip handles clock wrap");

constexpr bool timeline_steps_are_balanced() {
    uint32_t previous = 0, total = 0;
    for (uint32_t deadline = 48; deadline <= 13488; deadline += 48) {
        const uint32_t view = car_auto_view(0, 0, deadline, 720, 1);
        const uint32_t delta = (view + 720 - previous) % 720;
        if (delta != 2 && delta != 3) return false;
        total += delta; previous = view;
    }
    return total == 719;
}
static_assert(timeline_steps_are_balanced(), "Fixed cadence distributes fractional view steps without drift");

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
