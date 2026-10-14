#pragma once
#include "CarViewControl.hpp"

// Tilt sets angular velocity, rather than an absolute car viewpoint.
// Keep the established sign: positive tilt decreases the frame index.
class CarMotionControl {
public:
    constexpr void reset(uint32_t selected, uint32_t count) {
        _count = count;
        _selected = count ? selected % count : 0;
        _remainder = 0;
        _direction = 0;
    }
    constexpr double speed(float relative) const {
        const double angle = relative > 2.0f ? relative - 2.0f :
                             relative < -2.0f ? relative + 2.0f : 0.0;
        // Two thirds of the original gain and saturation, without decode pacing.
        const double rate = angle * _count / 270.0;
        const double limit = _count / 9.0;
        return rate > limit ? limit : rate < -limit ? -limit : rate;
    }
    constexpr uint32_t advance(float relative, double dt) {
        if (!_count || dt <= 0) return _selected;
        // Do not catch up time spent in a blocked sensor read or a paused app.
        if (dt > 0.1) dt = 0.1;
        const double rate = speed(relative);
        const int direction = rate > 0 ? 1 : rate < 0 ? -1 : 0;
        if (direction != _direction || !direction) _remainder = 0;
        _direction = direction;
        _remainder += rate * dt;
        const int32_t steps = static_cast<int32_t>(_remainder);
        _remainder -= steps;
        _selected = car_frame_step(_selected, steps, _count);
        return _selected;
    }
private:
    uint32_t _selected = 0, _count = 0;
    double _remainder = 0;
    int _direction = 0;
};
