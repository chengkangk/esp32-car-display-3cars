#pragma once
#include <cstdint>
#include "CarPerf.h"

// Caller provides task/ISR exclusion. No allocation, clocks or output here.
class CarMotionTrace {
public:
    struct Event { uint32_t us = 0, index = 0, stage = 0, detail = 0; };
    static constexpr unsigned capacity = 128;
    constexpr void begin(uint32_t epoch, bool freeze_on_stall = true) {
        next_ = count_ = overwritten_ = last_panel_ = gui_index_ = 0;
        completed_ = requests_ = gap_ = 0;
        last_target_ = UINT32_MAX; threshold_ = 80000; direction_ = 0;
        captured_ = have_panel_ = gui_pending_ = flushing_car_ = false;
        epoch_ = epoch; freeze_on_stall_ = freeze_on_stall; active_ = true;
    }
    constexpr void stop() { active_ = false; }
    constexpr void record(uint32_t us, car_trace_stage_t stage, uint32_t index,
                          uint32_t epoch, uint32_t detail) {
        if (!active_ || epoch != epoch_) return;
        if (stage == CAR_TRACE_TARGET) {
            const int32_t rate = static_cast<int32_t>(detail);
            const int direction = rate > 0 ? 1 : rate < 0 ? -1 : 0;
            if (direction != direction_ || !direction) {
                have_panel_ = false; completed_ = requests_ = 0;
            }
            direction_ = direction;
            const int64_t speed = rate < 0 ? -int64_t(rate) : int64_t(rate);
            // Three expected source-frame periods, at least 80 ms. Slow
            // discrete source frames and neutral must not look like stalls.
            const uint32_t expected = speed ? static_cast<uint32_t>(3000000000LL / speed) : 500000;
            threshold_ = expected < 80000 ? 80000 : expected > 500000 ? 500000 : expected;
            if (index != last_target_) { ++requests_; last_target_ = index; }
        }
        if (stage == CAR_TRACE_GUI && detail != 3) { gui_index_ = index; gui_pending_ = true; }
        if (stage == CAR_TRACE_FLUSH_BEGIN) {
            flushing_car_ = gui_pending_;
            if (!flushing_car_) return;
            flush_index_ = gui_index_; gui_pending_ = false; index = flush_index_;
        }
        if (stage == CAR_TRACE_PANEL) {
            if (!flushing_car_) return; // Exclude status/overlay-only refreshes.
            flushing_car_ = false; index = flush_index_;
            const uint32_t gap = us - last_panel_;
            const bool stalled = direction_ && have_panel_ && completed_ >= 4 &&
                requests_ >= 2 && gap > threshold_;
            detail = have_panel_ ? gap : 0;
            last_panel_ = us; have_panel_ = true; ++completed_; requests_ = 0;
            if (stalled && freeze_on_stall_) { captured_ = true; gap_ = gap; }
        }
        events_[next_] = {us, index, static_cast<uint32_t>(stage), detail};
        next_ = (next_ + 1) % capacity;
        if (count_ < capacity) ++count_;
        else ++overwritten_;
        if (captured_) active_ = false; // Preserve the first long-gap context.
    }
    constexpr Event event(unsigned i) const {
        return i < count_ ? events_[(next_ + capacity - count_ + i) % capacity] : Event{};
    }
    constexpr uint32_t epoch() const { return epoch_; }
    constexpr uint32_t gap() const { return gap_; }
    constexpr unsigned size() const { return count_; }
    constexpr unsigned overwritten() const { return overwritten_; }
    constexpr bool captured() const { return captured_; }
private:
    Event events_[capacity]{};
    uint32_t epoch_ = 0, next_ = 0, count_ = 0, overwritten_ = 0;
    uint32_t last_target_ = UINT32_MAX, last_panel_ = 0, gui_index_ = 0, flush_index_ = 0;
    uint32_t threshold_ = 80000, completed_ = 0, requests_ = 0, gap_ = 0;
    int direction_ = 0;
    bool active_ = false, captured_ = false, have_panel_ = false, gui_pending_ = false, flushing_car_ = false;
    bool freeze_on_stall_ = true;
};
