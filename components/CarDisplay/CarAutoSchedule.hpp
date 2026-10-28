#pragma once
#include <cstdint>

// Auto keeps its angular speed even when the display cannot present every view.
// Predict only a few bounded future views, spaced by the observed work budget.
constexpr uint32_t car_auto_period_update(uint32_t previous, uint32_t read_us, uint32_t decode_us) {
    uint32_t sample = read_us > decode_us ? read_us : decode_us;
    if (!sample) return previous;
    if (sample < 16000) sample = 16000;
    if (sample > 100000) sample = 100000;
    return (previous * 3 + sample) / 4;
}
constexpr uint32_t car_auto_ahead_steps(uint32_t count, int32_t rate_milli,
                                        uint32_t period_us, uint32_t horizon) {
    if (!count || !rate_milli || !horizon) return 0;
    const uint64_t speed = rate_milli < 0 ? -int64_t(rate_milli) : rate_milli;
    const uint64_t distance = (speed * period_us * horizon + 500000000ULL) / 1000000000ULL;
    uint32_t steps = distance > count / 2 ? count / 2 : static_cast<uint32_t>(distance);
    if (!steps) steps = 1;
    return steps;
}
constexpr uint32_t car_auto_prediction_period(uint32_t work_us, uint32_t panel_us) {
    return work_us > panel_us ? work_us : panel_us;
}
constexpr bool car_auto_due(uint32_t now, uint32_t deadline) {
    return static_cast<int32_t>(now - deadline) >= 0;
}
constexpr uint32_t car_auto_next_deadline(uint32_t now, uint32_t deadline, uint32_t period_ms) {
    const uint32_t next = deadline + period_ms;
    return car_auto_due(now, next) ? now + period_ms : next;
}
