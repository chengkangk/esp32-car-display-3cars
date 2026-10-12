#include "../components/CarDisplay/CarTouchInertia.hpp"
#include "../components/CarDisplay/CarViewControl.hpp"

constexpr bool inertia_tests() {
    CarTouchInertia forward, reverse;
    forward.press(0); reverse.press(0);
    for (uint32_t t = 20; t <= 100; t += 20) {
        forward.sample(20, t); reverse.sample(-20, t);
    }
    forward.release(100); reverse.release(100);
    int32_t total = 0;
    for (uint32_t t = 116; t < 800; t += 16) {
        const auto f = forward.advance(t), r = reverse.advance(t);
        if (f < 0 || f != -r) return false;
        total += f;
    }
    total += forward.advance(800);
    if (total < 80 || total > 84 || forward.advance(1000) != 0) return false;
    if (car_frame_step(0, total, 720) != 720u - total) return false;
    // A delayed GUI tick integrates the same distance rather than running longer.
    CarTouchInertia delayed;
    delayed.press(0);
    for (uint32_t t = 20; t <= 100; t += 20) delayed.sample(20, t);
    delayed.release(100);
    const int32_t single = delayed.advance(2000);
    if (single < total - 1 || single > total + 1 || delayed.advance(2100)) return false;
    // Holding still before release, taps and cancellation do not coast.
    delayed.press(0); delayed.sample(20, 20); delayed.release(121);
    if (delayed.advance(200)) return false;
    delayed.press(300); delayed.release(320);
    if (delayed.advance(400)) return false;
    delayed.press(0); delayed.sample(20, 20); delayed.release(20); delayed.press(30);
    if (delayed.advance(100)) return false;
    delayed.sample(20, 50); delayed.release(50); delayed.cancel();
    if (delayed.advance(100)) return false;
    // Latest direction wins after a reversal, including uint32 tick wrap.
    delayed.press(UINT32_MAX - 30);
    delayed.sample(20, UINT32_MAX - 10); delayed.sample(-20, 9); delayed.release(9);
    return delayed.advance(709) < 0;
}
static_assert(inertia_tests(), "Touch inertia direction, bounds, cancellation and tick wrap");
