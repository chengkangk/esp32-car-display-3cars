#pragma once

class CarMotionFilter {
public:
    constexpr void reset(float neutral) { _neutral = _angle = neutral; }
    constexpr float update(float measured, float gyro_dps, float dt) {
        if (dt <= 0) return _angle - _neutral;
        if (dt > 0.1f) dt = 0.1f;
        const float relative = measured - _neutral;
        const float previous = _angle - _neutral;
        // Neutral and a definite reversal must not wait for an old estimate.
        if ((relative >= -2.0f && relative <= 2.0f) ||
            (relative > 2.0f && previous < 0) ||
            (relative < -2.0f && previous > 0)) {
            _angle = measured;
        } else {
            // 25 ms correction constant, independent of sensor-read timing.
            const float weight = dt / (0.025f + dt);
            _angle = (1 - weight) * (_angle + gyro_dps * dt) + weight * measured;
            // A confirmed tilt should start without waiting in the dead zone.
            const float filtered = _angle - _neutral;
            if ((relative > 2.0f && filtered <= 2.0f) ||
                (relative < -2.0f && filtered >= -2.0f)) _angle = measured;
        }
        return _angle - _neutral;
    }
private:
    float _neutral = 0, _angle = 0;
};
