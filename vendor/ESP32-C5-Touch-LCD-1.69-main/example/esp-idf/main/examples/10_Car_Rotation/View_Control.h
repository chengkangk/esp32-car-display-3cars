#pragma once
#include <stdint.h>

typedef struct {
    uint32_t first, second, weight;
} car_auto_pair_t;

car_auto_pair_t car_auto_pair(float degrees, uint32_t count);

/* Five-bit weight, with separated RGB lanes to prevent channel carry. */
static inline uint16_t car_blend_rgb565(uint16_t first, uint16_t second, uint32_t weight)
{
    const uint32_t mask = 0x07e0f81f;
    uint32_t a = (first | ((uint32_t)first << 16)) & mask;
    uint32_t b = (second | ((uint32_t)second << 16)) & mask;
    uint32_t mixed = ((a * (32 - weight) + b * weight) >> 5) & mask;
    return (uint16_t)(mixed | (mixed >> 16));
}

float car_wrap_degrees(float angle);
uint32_t car_frame_index(float degrees, uint32_t count);
float car_drag_degrees(float degrees, int32_t dx, float pixels_per_turn);
float car_auto_degrees(float degrees, float elapsed_seconds, float seconds_per_turn);
void car_control_selftest(void);
