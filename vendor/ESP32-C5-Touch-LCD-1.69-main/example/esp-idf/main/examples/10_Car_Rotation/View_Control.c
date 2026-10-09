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
    ESP_LOGI("view_control", "boundary and bidirectional wrap selftests passed");
}
