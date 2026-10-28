#include "../components/CarDisplay/CarMotionTrace.hpp"
static_assert(sizeof(CarMotionTrace) <= 2304, "Bounded diagnostic memory");
constexpr bool ring_tests() {
    CarMotionTrace t;
    t.record(1, CAR_TRACE_SAMPLE, 0, 7, 0);
    if (t.size()) return false;
    t.begin(7); t.record(2, CAR_TRACE_SAMPLE, 0, 8, 0);
    if (t.size()) return false;
    for (unsigned i = 0; i < 150; ++i) t.record(i * 10, CAR_TRACE_SAMPLE, i, 7, 16);
    if (t.size() != 128 || t.overwritten() != 22 || t.event(0).index != 22 || t.event(127).index != 149) return false;
    t.stop(); t.record(9999, CAR_TRACE_SAMPLE, 999, 7, 0);
    if (t.event(127).index != 149) return false;
    t.begin(9);
    return t.epoch() == 9 && !t.size() && !t.captured();
}
static_assert(ring_tests(), "Inactive/epoch rejection, chronological ring overwrite, stop and new session");
constexpr bool gap_tests(uint32_t start, int32_t rate, uint32_t period) {
    CarMotionTrace t; t.begin(2);
    uint32_t target = 100, stamp = start;
    for (unsigned frame = 0; frame < 5; ++frame) {
        t.record(stamp + 1, CAR_TRACE_TARGET, ++target, 2, static_cast<uint32_t>(rate));
        t.record(stamp + 2, CAR_TRACE_TARGET, ++target, 2, static_cast<uint32_t>(rate));
        t.record(stamp + 3, CAR_TRACE_GUI, target, 2, 2);
        t.record(stamp + 4, CAR_TRACE_FLUSH_BEGIN, 0, 2, 0);
        stamp += period;
        t.record(stamp, CAR_TRACE_PANEL, 0, 2, 0);
        if (t.captured()) return false;
    }
    t.record(stamp + 1, CAR_TRACE_TARGET, ++target, 2, static_cast<uint32_t>(rate));
    t.record(stamp + 2, CAR_TRACE_TARGET, ++target, 2, static_cast<uint32_t>(rate));
    t.record(stamp + 3, CAR_TRACE_GUI, target, 2, 2);
    t.record(stamp + 4, CAR_TRACE_FLUSH_BEGIN, 0, 2, 0);
    t.record(stamp + 100001, CAR_TRACE_PANEL, 0, 2, 0);
    const bool expected = rate == 120000 || rate == -120000;
    if (t.captured() != expected) return false;
    if (expected) {
        if (t.gap() != 100001 || t.event(t.size()-1).stage != CAR_TRACE_PANEL) return false;
        const auto size = t.size();
        t.record(stamp + 200000, CAR_TRACE_SAMPLE, 999, 2, 0);
        if (t.size() != size) return false;
    }
    return true;
}
static_assert(gap_tests(0, 120000, 40000), "Capture and freeze actual high-rate long-gap context");
static_assert(gap_tests(0xffffff00, -120000, 40000), "Signed reverse rate and timer wrap");
static_assert(gap_tests(0, 8000, 125000), "Expected slow discrete frames are not stalls");
constexpr bool ignored_refreshes() {
    CarMotionTrace t; t.begin(1);
    t.record(5, CAR_TRACE_PANEL, 0, 1, 0);
    if (t.size()) return false;
    t.record(10, CAR_TRACE_GUI, 1, 1, 3); // No changed pixels: no DMA expected.
    t.record(11, CAR_TRACE_FLUSH_BEGIN, 0, 1, 0);
    t.record(20, CAR_TRACE_PANEL, 0, 1, 0);
    return t.size() == 1;
}
static_assert(ignored_refreshes(), "Ignore overlay-only refresh and empty dirty plan");
constexpr bool gui_can_advance_during_previous_dma() {
    CarMotionTrace t; t.begin(1);
    t.record(10, CAR_TRACE_GUI, 1, 1, 2);
    t.record(11, CAR_TRACE_FLUSH_BEGIN, 0, 1, 0);
    t.record(20, CAR_TRACE_GUI, 2, 1, 2);
    t.record(30, CAR_TRACE_PANEL, 0, 1, 0);
    if (t.event(t.size()-1).index != 1) return false;
    t.record(31, CAR_TRACE_FLUSH_BEGIN, 0, 1, 0);
    t.record(50, CAR_TRACE_PANEL, 0, 1, 0);
    return t.event(t.size()-1).index == 2 && t.event(t.size()-1).detail == 20;
}
static_assert(gui_can_advance_during_previous_dma(), "Latch car index at first flush, preserve pending GUI during prior final DMA");
constexpr bool touch_trace_does_not_freeze() {
    CarMotionTrace t; t.begin(1, false);
    uint32_t us = 0;
    for (unsigned i = 0; i < 8; ++i) {
        t.record(us + 1, CAR_TRACE_TARGET, i * 2, 1, 120000);
        t.record(us + 2, CAR_TRACE_TARGET, i * 2 + 1, 1, 120000);
        t.record(us + 3, CAR_TRACE_GUI, i, 1, 2);
        t.record(us + 4, CAR_TRACE_FLUSH_BEGIN, 0, 1, 0);
        us += i == 7 ? 120000 : 40000;
        t.record(us, CAR_TRACE_PANEL, 0, 1, 0);
    }
    return !t.captured() && t.event(t.size() - 1).stage == CAR_TRACE_PANEL;
}
static_assert(touch_trace_does_not_freeze(), "On-demand Touch trace keeps its rolling window");
