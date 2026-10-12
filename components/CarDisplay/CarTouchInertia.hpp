#pragma once
#include <cstdint>

// GUI-thread state only. Velocity uses the same signed frame delta as dragging.
class CarTouchInertia {
public:
    constexpr void cancel() { *this = CarTouchInertia{}; }
    constexpr void press(uint32_t now) { cancel(); sample_tick = move_tick = now; }
    constexpr void sample(int32_t pixels, uint32_t now) {
        const uint32_t dt = now - sample_tick;
        if (!dt) return;
        sample_tick = now;
        if (dt > 150) velocity = 0;
        const float instant = static_cast<float>(pixels) * 500.0f / dt;
        const float weight = static_cast<float>(dt) / (60.0f + dt);
        // A reversal must shed the old direction immediately.
        if (instant * velocity < 0) velocity = 0;
        velocity += weight * (instant - velocity);
        if (velocity > 240) velocity = 240;
        if (velocity < -240) velocity = -240;
        if (pixels) move_tick = now;
    }
    constexpr void release(uint32_t now) {
        if (now - move_tick > 100 || (velocity < 8 && velocity > -8)) { cancel(); return; }
        started = now; elapsed = 0; remainder = 0; active = true;
    }
    constexpr int32_t advance(uint32_t now) {
        if (!active) return 0;
        uint32_t end = now - started;
        if (end > 700) end = 700;
        // Integrate linear deceleration over wall time, including delayed ticks.
        const float dt = static_cast<float>(end - elapsed);
        remainder += velocity * dt / 1000.0f *
                     (1.0f - static_cast<float>(end + elapsed) / 1400.0f);
        elapsed = end;
        const int32_t frames = static_cast<int32_t>(remainder);
        remainder -= frames;
        if (end == 700) active = false;
        return frames;
    }
private:
    float velocity = 0, remainder = 0;
    uint32_t sample_tick = 0, move_tick = 0, started = 0, elapsed = 0;
    bool active = false;
};
