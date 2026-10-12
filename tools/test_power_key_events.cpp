#include "../components/ScreenPower/PowerKeyEvents.hpp"
using namespace power_key;

constexpr bool check_keys()
{
    Events keys;
    if (keys.consume(PRESS, 100) != Action::None) return false;
    if (keys.consume(SHORT | RELEASE, 200) != Action::ToggleScreen) return false;
    if (keys.consume(0x80, 300) != Action::None) return false;
    if (keys.consume(PRESS, 1000) != Action::None) return false;
    if (keys.consume(LONG, 3500) != Action::None) return false; // Hardware LONG isn't 3s.
    if (keys.consume(0, 3999) != Action::None) return false;
    if (keys.consume(0, 4000) != Action::ShowMenu) return false;
    if (keys.consume(0, 6000) != Action::None) return false; // Only once per hold.
    if (keys.consume(SHORT | RELEASE, 6100) != Action::None) return false;
    if (keys.consume(PRESS, 6200) != Action::None) return false;
    if (keys.consume(SHORT | RELEASE, 6300) != Action::ToggleScreen) return false;
    if (keys.consume(PRESS, 7000) != Action::None) return false;
    if (keys.consume(RELEASE, 10000) != Action::ShowMenu) return false;
    // Unsigned elapsed time must survive the 32-bit millisecond counter wrapping.
    if (keys.consume(PRESS, 0xffffff00U) != Action::None) return false;
    if (keys.consume(0, 0x00000ab7U) != Action::None) return false;
    return keys.consume(0, 0x00000ab8U) == Action::ShowMenu;
}
static_assert(check_keys(), "PWR 3s threshold, release suppression or wrap handling regressed");
