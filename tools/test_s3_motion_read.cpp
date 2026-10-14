#include "../components/CarDisplay/CarMotionReadPolicy.hpp"
#include <initializer_list>
static_assert(car_motion_read_state(100, 99, 98, 720, 40000) == 1);
static_assert(car_motion_read_state(100, 98, 98, 720, 40000) == 1);
static_assert(car_motion_read_state(100, 97, 98, 720, 40000) == 0);
static_assert(car_motion_read_state(100, 101, 98, 720, 40000) == -1);
static_assert(car_motion_read_state(100, 100, 98, 720, 40000) == -1);
static_assert(car_motion_read_state(0, 719, 718, 720, 80000) == 1);
static_assert(car_motion_read_state(719, 0, 1, 720, -80000) == 1);
static_assert(car_motion_read_state(100, 103, 102, 720, -40000) == 0);
static_assert(car_motion_read_state(100, 99, 100, 720, 0) == -1);
constexpr bool all_arcs() {
    for (uint32_t shown = 0; shown < 720; ++shown) {
        for (int direction : {-1, 1}) {
            const auto wrap = [](int value) { return uint32_t((value + 720) % 720); };
            const auto target = wrap(int(shown) + direction * 5);
            const int rate = -direction * 80000;
            for (int step = 1; step <= 8; ++step) {
                if (car_motion_read_state(shown, wrap(int(shown) + direction * step), target, 720, rate) !=
                    (step <= 5 ? 1 : 0)) return false;
                if (car_motion_read_state(shown, wrap(int(shown) - direction * step), target, 720, rate) != -1)
                    return false;
            }
        }
    }
    return true;
}
static_assert(all_arcs(), "Both directions, wrap and future/obsolete views for every starting view");
