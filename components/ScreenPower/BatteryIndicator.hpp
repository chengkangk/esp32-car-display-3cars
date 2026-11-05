#pragma once
#include <cstdint>

namespace battery_indicator {
// Values match the original status bar's four levels and charging icon.
constexpr int unknown = -1;
constexpr int from_registers(uint8_t status0, uint8_t status1, uint8_t percent)
{
    if (!(status0 & (1U << 3)) || percent > 100) return unknown;
    if (((status1 >> 5) & 7U) == 1) return 4;
    const int clamped = percent == 0 ? 1 : percent;
    return (clamped - 1) / 25;
}
}
