#pragma once
#include <cstdint>

// Touch direction uses frame indices (+1/-1), independently of Motion's rate.
constexpr uint32_t car_touch_progress(uint32_t from, uint32_t to,
                                     uint32_t count, int direction) {
    if (!count || from >= count || to >= count) return 0;
    return direction > 0 ? (to + count - from) % count : (from + count - to) % count;
}

// -1: obsolete/opposite; 0: useful prediction not requested yet; 1: displayable.
// Exact demand always wins, including a reversal before the screen catches up.
constexpr int car_touch_read_state(uint32_t shown, uint32_t candidate,
                                   uint32_t target, uint32_t count, int direction) {
    if (!count || candidate >= count || target >= count) return -1;
    if (candidate == target) return 1;
    if (shown >= count || candidate == shown || !direction) return -1;
    const uint32_t demand = car_touch_progress(shown, target, count, direction);
    const uint32_t progress = car_touch_progress(shown, candidate, count, direction);
    // A short reversal may leave demand behind the display in the new direction.
    // Only exact demand is safe until that first new-direction frame is shown.
    if (demand > count / 2 || progress > count / 2) return -1;
    return progress <= demand ? 1 : 0;
}

// A useful intermediate result must not replace a more advanced pending view.
// Compare against the current direction/target, never a stale direction snapshot.
constexpr bool car_touch_keep_pending(uint32_t shown, uint32_t pending,
                                      uint32_t incoming, uint32_t target,
                                      uint32_t count, int direction) {
    if (car_touch_read_state(shown, pending, target, count, direction) != 1) return false;
    if (incoming == target) return false;
    if (pending == target) return true;
    if (car_touch_read_state(shown, incoming, target, count, direction) != 1) return true;
    return car_touch_progress(shown, pending, count, direction) >
           car_touch_progress(shown, incoming, count, direction);
}
