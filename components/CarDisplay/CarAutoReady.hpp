#pragma once
#include <cstddef>
#include <cstdint>
#include "CarAutoSchedule.hpp"
#include "CarFrameCache.hpp"

// Absolute-time sampling preserves the 13.5 s angular target; source-index
// increments need not be constant. Touch retains its original 16 ms timer.
constexpr uint32_t CAR_AUTO_SAMPLE_MS = 40;
constexpr uint32_t CAR_AUTO_PREROLL_MS = 80;
constexpr uint32_t CAR_AUTO_GUI_MS = 8;
constexpr bool car_auto_due(uint32_t now, uint32_t due) {
    return static_cast<int32_t>(now - due) >= 0;
}
constexpr uint32_t car_auto_view(uint32_t anchor, uint64_t offset,
                                 uint32_t count, int index_direction) {
    if (!count) return 0;
    const uint32_t travel = static_cast<uint32_t>((offset % CAR_AUTO_REVOLUTION_MS) * count /
                                                 CAR_AUTO_REVOLUTION_MS);
    return car_neighbor(anchor, index_direction > 0 ? int(travel) : -int(travel), count);
}
constexpr uint64_t car_auto_catch_up(uint32_t now, uint32_t origin, uint64_t offset) {
    const uint32_t due = origin + static_cast<uint32_t>(offset);
    const int32_t late = static_cast<int32_t>(now - due);
    return late >= static_cast<int32_t>(CAR_AUTO_SAMPLE_MS) ?
        offset + (static_cast<uint32_t>(late) / CAR_AUTO_SAMPLE_MS + 1) * uint64_t(CAR_AUTO_SAMPLE_MS) : offset;
}
struct CarAutoInputChoice {
    uint64_t offset;
    uint32_t skipped;
    bool reused, discarded;
};
constexpr CarAutoInputChoice car_auto_choose_input(uint32_t now, uint32_t origin, uint64_t offset,
                                                   bool started, bool useful) {
    const uint64_t later = car_auto_catch_up(now, origin, offset);
    if (later == offset) return {offset,0,false,false};
    if (started && useful) return {offset,0,true,false};
    return {later,static_cast<uint32_t>((later-offset)/CAR_AUTO_SAMPLE_MS),false,started};
}
constexpr bool car_auto_offer_next(uint32_t now, uint32_t due) {
    return !car_auto_due(now, due + CAR_AUTO_SAMPLE_MS);
}
// Caller owns synchronization and references. No allocation or freeing inside
// the lock. Three prepared frames replace Auto's historical eight-frame LRU.
template<typename T, size_t N = 3> class CarAutoReady {
public:
    struct Item { T value{}; uint32_t due = 0; };
    constexpr size_t size() const { return size_; }
    constexpr bool full() const { return size_ == N; }
    constexpr T back() const { return size_ ? items_[(head_ + size_ - 1) % N].value : T{}; }
    constexpr bool push(T value, uint32_t due) {
        if (full()) return false;
        items_[(head_ + size_) % N] = {value, due}; ++size_; return true;
    }
    constexpr Item pop() {
        if (!size_) return {};
        const Item item = items_[head_]; items_[head_] = {};
        head_ = (head_ + 1) % N; --size_; return item;
    }
    constexpr Item popDue(uint32_t now) {
        return size_ && car_auto_due(now, items_[head_].due) ? pop() : Item{};
    }
private:
    Item items_[N]{};
    size_t head_ = 0, size_ = 0;
};
