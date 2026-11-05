#pragma once
#include <cstdint>

namespace power_key {
constexpr uint8_t SHORT = 1U << 3;
constexpr uint8_t LONG = 1U << 2;
constexpr uint8_t PRESS = 1U << 1;
constexpr uint8_t RELEASE = 1U << 0;
constexpr uint8_t MASK = SHORT | PRESS | RELEASE;
enum class Action { None, PowerOff, ShowMenu };

class Events {
public:
    constexpr Action consume(uint8_t irq, uint32_t now_ms)
    {
        if ((irq & PRESS) && !_held) {
            _held = true;
            _shown = false;
            _short_allowed = true;
            _began = now_ms;
        }
        const bool show = _held && !_shown && (now_ms - _began >= 3000U);
        if (show) {
            _shown = true;
            _short_allowed = false;
        }
        if (irq & RELEASE) _held = false;
        if (show) return Action::ShowMenu;
        // Require a fresh press after startup: releasing the key used to power
        // on must not immediately power off again. Consume each tap only once.
        if ((irq & SHORT) && _short_allowed) {
            _short_allowed = false;
            return Action::PowerOff;
        }
        return Action::None;
    }
private:
    bool _held = false;
    bool _shown = false;
    bool _short_allowed = false;
    uint32_t _began = 0;
};
}
