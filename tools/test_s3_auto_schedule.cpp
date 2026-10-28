#include "../components/CarDisplay/CarAutoSchedule.hpp"
#include "../components/CarDisplay/CarViewControl.hpp"

constexpr bool rotation(int direction) {
    CarAutoControl input;
    input.reset(0);
    uint32_t view = 317;
    int32_t total = 0;
    for (uint32_t now = 0; now < 13500;) {
        now += now % 3 ? 16 : 47;
        if (now > 13500) now = 13500;
        const int32_t delta = input.advance(now, 720, direction);
        total += delta;
        view = car_frame_step(view, delta, 720);
    }
    return total == direction * 720 && view == 317;
}
static_assert(rotation(1) && rotation(-1), "13.5 seconds per turn, both directions");
constexpr bool boundaries() {
    CarAutoControl input;
    input.reset(0xfffffff0U);
    if (input.advance(16, 720, 1) != 1) return false;
    if (input.advance(32, 720, 1) != 1) return false;
    input.reset(100000);
    if (input.advance(100016, 720, -1) != 0) return false;
    if (input.advance(100032, 720, -1) != -1) return false;
    input.reset(0);
    if (input.advance(1000, 0, 1) != 0) return false;
    if (input.advance(1016, 720, 0) != 0) return false;
    if (input.advance(1032, 720, 1) != 0) return false;
    input.reset(0);
    return input.advance(27040, 720, 1) == 2;
}
static_assert(boundaries(), "Clock wrap, no material, pause, reversal, delayed tick");
int main() {}
