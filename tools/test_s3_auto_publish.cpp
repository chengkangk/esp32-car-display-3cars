#include "../components/CarDisplay/CarTouchReadPolicy.hpp"
#include <initializer_list>
constexpr bool pending_progress() {
    for (uint32_t shown = 0; shown < 720; ++shown) for (int direction : {-1, 1}) {
        const auto at = [=](int n) constexpr {
            return static_cast<uint32_t>((static_cast<int>(shown) + direction*n + 720) % 720);
        };
        if (!car_touch_keep_pending(shown, at(3), at(1), at(5), 720, direction)) return false;
        if (car_touch_keep_pending(shown, at(1), at(3), at(5), 720, direction)) return false;
        if (car_touch_keep_pending(shown, at(3), at(5), at(5), 720, direction)) return false;
        if (!car_touch_keep_pending(shown, at(5), at(3), at(5), 720, direction)) return false;
        // A queued future view must not hide the exact current demand.
        if (car_touch_keep_pending(shown, at(6), at(5), at(5), 720, direction)) return false;
        // Reversal: old-direction pending cannot block the new exact target.
        if (car_touch_keep_pending(shown, at(3), at(-2), at(-2), 720, -direction)) return false;
    }
    return !car_touch_keep_pending(0, 0, 0, 0, 0, 1);
}
static_assert(pending_progress(), "Auto pending must not regress; wrap and reversal must converge");
int main() {}
