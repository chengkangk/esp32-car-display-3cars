#pragma once
#include <stdint.h>

float car_wrap_degrees(float angle);
uint32_t car_frame_index(float degrees, uint32_t count);
float car_drag_degrees(float degrees, int32_t dx, float pixels_per_turn);
void car_control_selftest(void);
