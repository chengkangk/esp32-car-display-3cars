#include "../components/CarDisplay/CarTouchReadPolicy.hpp"
#include "../components/CarDisplay/CarFrameCache.hpp"
#include <initializer_list>

static_assert(car_touch_read_state(100, 105, 110, 720, 1) == 1);
static_assert(car_touch_read_state(100, 110, 110, 720, 1) == 1);
static_assert(car_touch_read_state(100, 111, 110, 720, 1) == 0);
static_assert(car_touch_read_state(100, 99, 110, 720, 1) == -1);
static_assert(car_touch_read_state(100, 100, 110, 720, 1) == -1);
static_assert(car_touch_read_state(100, 99, 90, 720, -1) == 1);
static_assert(car_touch_read_state(0, 719, 718, 720, -1) == 1);
static_assert(car_touch_read_state(719, 0, 1, 720, 1) == 1);
// Reverse before the display catches the previous drag: only exact demand is safe.
static_assert(car_touch_read_state(100, 105, 110, 720, -1) == -1);
static_assert(car_touch_read_state(100, 115, 110, 720, -1) == -1);
static_assert(car_touch_read_state(100, 110, 110, 720, -1) == 1);
// Holding/releasing must settle at the final target, never show a future prediction.
static_assert(car_touch_read_state(100, 101, 100, 720, 1) == 0);
static_assert(car_touch_read_state(100, 100, 100, 720, 1) == 1);
static_assert(car_touch_read_state(UINT32_MAX, 0, 0, 720, 1) == 1);
static_assert(car_touch_read_state(UINT32_MAX, 1, 0, 720, 1) == -1);
static_assert(car_touch_read_state(0, 0, 0, 0, 1) == -1);
static_assert(car_touch_read_state(0, 720, 0, 720, 1) == -1);
static_assert(car_touch_read_state(0, 1, 720, 720, 1) == -1);

constexpr bool all_touch_arcs() {
    for (uint32_t shown = 0; shown < 720; ++shown) {
        for (int direction : {-1, 1}) {
            const auto target = car_neighbor(shown, direction * 7, 720);
            for (int step = 1; step <= 10; ++step) {
                const auto frame = car_neighbor(shown, direction * step, 720);
                if (car_touch_progress(shown, frame, 720, direction) != uint32_t(step)) return false;
                if (car_touch_read_state(shown, frame, target, 720, direction) != (step <= 7 ? 1 : 0))
                    return false;
                if (car_touch_read_state(shown, car_neighbor(shown, -direction * step, 720),
                    target, 720, direction) != -1) return false;
            }
            // New targets can advance on every read. Every completed frame on
            // the requested arc remains useful rather than starving display.
            uint32_t visible = shown;
            for (int step = 1; step <= 30; ++step) {
                const auto completed = car_neighbor(shown, direction * step, 720);
                const auto newest = car_neighbor(completed, direction * 5, 720);
                if (car_touch_read_state(visible, completed, newest, 720, direction) != 1) return false;
                visible = completed;
            }
            const auto old = car_neighbor(shown, direction * 5, 720);
            const auto reverse = car_neighbor(shown, -direction * 3, 720);
            if (car_touch_read_state(shown, old, reverse, 720, -direction) != -1) return false;
        }
    }
    return true;
}
static_assert(all_touch_arcs(), "All 720 origins: direction, wrap, progressing demand and reversal");
