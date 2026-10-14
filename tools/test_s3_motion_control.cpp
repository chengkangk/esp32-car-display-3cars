#include "../components/CarDisplay/CarMotionControl.hpp"
#include "../components/CarDisplay/CarMotionFilter.hpp"
#include "../components/CarDisplay/CarMotionFramePolicy.hpp"

constexpr bool motion_tests() {
    CarMotionControl right, left;
    right.reset(0, 720); left.reset(0, 720);
    // A held tilt keeps moving for multiple complete turns in both directions.
    for (int i = 0; i < 1200; ++i) {
        const auto r = right.advance(17.0f, 0.025);
        const auto l = left.advance(-17.0f, 0.025);
        if (r != (720 - ((i + 1) % 720)) % 720 || l != (i + 1) % 720) return false;
    }
    const auto held = right.advance(0, 0.025);
    for (int i = 0; i < 1000; ++i)
        if (right.advance(i % 2 ? 2.0f : -2.0f, 0.025) != held) return false;
    // Reversing tilt reverses immediately; no return to the starting viewpoint.
    if (right.advance(-17.0f, 0.025) != (held + 1) % 720) return false;
    right.reset(10, 720);
    if (right.advance(17.0f, 0.0125) != 10 || right.advance(17.0f, 0.0125) != 9) return false;
    // Speed scales with tilt, saturates symmetrically, and survives smaller packs.
    if (right.speed(8) != 16 || right.speed(17) != 40 || right.speed(90) != 80 || right.speed(-90) != -80) return false;
    right.reset(0, 360);
    if (right.speed(17) != 20 || right.advance(17, 0.05) != 359) return false;
    right.reset(123, 720);
    if (right.advance(17, 0) != 123 || right.advance(17, -1) != 123 || right.advance(17, 10) != 119) return false;
    right.reset(0, 0);
    return right.advance(17, 0.025) == 0;
}
static_assert(motion_tests(), "Held tilt, neutral stop, reversal, wrap, fractional speed, reset and time bound");

constexpr bool fast_response_tests() {
    CarMotionFilter filter;
    CarMotionControl control;
    filter.reset(10); control.reset(100, 720);
    if (filter.update(22, 0, 0.016f) <= 2) return false;
    if (filter.update(-2, 0, 0.016f) != -12) return false;
    if (filter.update(10, 100, 0.016f) != 0) return false;
    // Reversal overrides even a gyro estimate still predicting the old sign.
    filter.update(22, 0, 0.016f);
    if (filter.update(-2, 500, 0.016f) != -12) return false;
    filter.reset(10);
    if (filter.update(11, 0, 0.016f) != 1 || filter.update(9, 0, 0.016f) != -1) return false;
    filter.update(22, 0, 0.016f);
    // Same-direction speed changes converge to over 90% within 5 samples.
    float result = 0;
    for (int i = 0; i < 5; ++i) result = filter.update(32, 0, 0.016f);
    if (result < 21 || result > 22) return false;
    // Old +0.8 frame must not delay a full reverse-frame request.
    if (control.advance(17, 0.02) != 100 || control.advance(-17, 0.025) != 101) return false;
    control.reset(100, 720);
    control.advance(17, 0.02); control.advance(0, 0.016);
    if (control.advance(17, 0.005) != 100) return false;
    filter.reset(30);
    return filter.update(30, 0, 0.016f) == 0;
}
static_assert(fast_response_tests(), "Fast signed reversal, neutral stop, 80 ms correction, remainder cancellation and reset");

constexpr bool revised_speed_tests() {
    CarMotionControl control; control.reset(0,720);
    if (control.speed(90) != 80 || control.speed(-90) != -80) return false;
    if (control.speed(12) < 26.666 || control.speed(12) > 26.667) return false;
    if (control.speed(7) < 13.333 || control.speed(7) > 13.334) return false;
    for (int i=0; i<360; ++i) control.advance(90,0.025);
    if (control.advance(0,0.025) != 0) return false; // Full turn in 9 seconds.
    control.reset(98,720); control.reset(100,720); // Rebase from old target to shown view.
    if (control.advance(-17,0.025) != 101) return false;
    if (!car_motion_frame_allowed(0,719,720,80000) || !car_motion_frame_allowed(719,0,720,-80000)) return false;
    if (car_motion_frame_allowed(100,101,720,80000) || car_motion_frame_allowed(100,99,720,-80000)) return false;
    if (car_motion_frame_allowed(100,99,720,0) || !car_motion_frame_allowed(100,100,720,0)) return false;
    return !car_motion_frame_allowed(0,0,0,0) && !car_motion_frame_allowed(720,0,720,1);
}
static_assert(revised_speed_tests(), "Original two-thirds gain/saturation, nine-second peak turn and frame-direction policy");
