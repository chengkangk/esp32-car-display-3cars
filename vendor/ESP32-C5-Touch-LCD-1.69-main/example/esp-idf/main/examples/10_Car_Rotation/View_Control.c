#include "View_Control.h"
#include "esp_log.h"
#include <assert.h>
#include <math.h>

float car_wrap_degrees(float angle)
{
    if (!isfinite(angle)) return 0;
    float wrapped = fmodf(angle, 360.0f);
    return wrapped < 0 ? wrapped + 360.0f : wrapped;
}

uint32_t car_frame_index(float degrees, uint32_t count)
{
    if (!count) return 0;
    return (uint32_t)lroundf(car_wrap_degrees(degrees) * count / 360.0f) % count;
}

float car_drag_degrees(float degrees, int32_t dx, float pixels_per_turn)
{
    if (pixels_per_turn <= 0) return car_wrap_degrees(degrees);
    return car_wrap_degrees(degrees + dx * 360.0f / pixels_per_turn);
}

float car_auto_degrees(float degrees, float elapsed_seconds, float seconds_per_turn)
{
    if (!isfinite(elapsed_seconds) || elapsed_seconds <= 0 ||
        !isfinite(seconds_per_turn) || seconds_per_turn <= 0) return car_wrap_degrees(degrees);
    return car_wrap_degrees(degrees + elapsed_seconds * 360.0f / seconds_per_turn);
}

car_auto_pair_t car_auto_pair(float degrees, uint32_t count)
{
    if (!count) return (car_auto_pair_t){0};
    float position = car_wrap_degrees(degrees) * count / 360.0f;
    uint32_t first = ((uint32_t)position / 2) * 2;
    if (first >= count) first = 0;
    uint32_t stride = count - first < 2 ? count - first : 2;
    uint32_t weight = (uint32_t)lroundf((position - first) * 32 / stride);
    if (weight > 32) weight = 32;
    return (car_auto_pair_t){first, (first + stride) % count, weight};
}

void car_control_selftest(void)
{
    assert(car_frame_index(-1, 360) == 359);
    assert(car_frame_index(360, 360) == 0);
    assert(car_frame_index(721, 360) == 1);
    assert(car_frame_index(180, 72) == 36);
    assert(car_frame_index(359.9f, 360) == 0);
    assert(car_frame_index(10, 0) == 0);
    assert(fabsf(car_drag_degrees(359, 2, 360) - 1) < 0.001f);
    assert(fabsf(car_drag_degrees(1, -2, 360) - 359) < 0.001f);
    assert(fabsf(car_drag_degrees(90, 280, 280) - 90) < 0.001f);
    assert(fabsf(car_drag_degrees(90, -280, 280) - 90) < 0.001f);
    assert(fabsf(car_auto_degrees(354, 1, 30) - 6) < 0.001f);
    assert(fabsf(car_auto_degrees(45, 30, 30) - 45) < 0.001f);
    assert(fabsf(car_auto_degrees(45, 60, 30) - 45) < 0.001f);
    assert(fabsf(car_auto_degrees(45, 0, 30) - 45) < 0.001f);
    assert(fabsf(car_auto_degrees(45, -1, 30) - 45) < 0.001f);
    assert(fabsf(car_auto_degrees(45, 1, 0) - 45) < 0.001f);
    assert(fabsf(car_auto_degrees(45, NAN, 30) - 45) < 0.001f);
    assert(fabsf(car_auto_degrees(336, 1, 15)) < 0.001f);
    assert(fabsf(car_auto_degrees(45, 15, 15) - 45) < 0.001f);
    car_auto_pair_t pair = car_auto_pair(359, 360);
    assert(pair.first == 358 && pair.second == 0 && pair.weight == 16);
    pair = car_auto_pair(359, 359);
    assert(pair.first == 358 && pair.second == 0 && pair.weight < 32);
    pair = car_auto_pair(360, 360);
    assert(pair.first == 0 && pair.second == 2 && pair.weight == 0);
    pair = car_auto_pair(45, 0);
    assert(pair.first == 0 && pair.second == 0 && pair.weight == 0);
    assert(car_blend_rgb565(0xf800, 0x001f, 0) == 0xf800);
    assert(car_blend_rgb565(0xf800, 0x001f, 32) == 0x001f);
    assert(car_blend_rgb565(0xf800, 0x001f, 16) == 0x780f);
    assert(car_blend_rgb565(0x07e0, 0x07e0, 16) == 0x07e0);
    assert(car_blend_rgb565(0xffff, 0xffff, 16) == 0xffff);
    ESP_LOGI("view_control", "boundary, bidirectional wrap and autoplay selftests passed");
}
