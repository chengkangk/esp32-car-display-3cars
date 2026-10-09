#include "Touch_Coordinates.h"

#include "bsp/esp-bsp.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "lvgl.h"

static const char *TAG = "touch_test";
static lv_indev_t *input;
static lv_obj_t *coordinate_label;
static lv_obj_t *marker;
static bool was_pressed;
static lv_point_t last_point = {.x = -1, .y = -1};
static uint32_t presses;
static uint32_t last_log_tick;
static uint32_t last_status_tick;

/* Use the BSP's display and touch transforms without additional calibration. */
static void poll_touch(lv_timer_t *timer)
{
    (void)timer;
    const uint32_t now = lv_tick_get();
    const bool pressed = lv_indev_get_state(input) == LV_INDEV_STATE_PRESSED;
    lv_point_t point;
    lv_indev_get_point(input, &point);

    if (now - last_status_tick >= 5000) {
        ESP_LOGI(TAG, "alive presses=%lu last=(%ld,%ld) state=%s",
                 (unsigned long)presses, (long)last_point.x, (long)last_point.y,
                 pressed ? "down" : "up");
        last_status_tick = now;
    }

    if (pressed) {
        if (point.x < 0 || point.x >= BSP_LCD_H_RES ||
            point.y < 0 || point.y >= BSP_LCD_V_RES) {
            if (now - last_log_tick >= 1000) {
                ESP_LOGW(TAG, "out-of-range point=(%ld,%ld)", (long)point.x, (long)point.y);
                last_log_tick = now;
            }
            return;
        }
        if (!was_pressed) {
            presses++;
        }
        if (!was_pressed || point.x != last_point.x || point.y != last_point.y) {
            lv_obj_remove_flag(marker, LV_OBJ_FLAG_HIDDEN);
            /* A fixed-size marker is clipped naturally at the screen edges. */
            lv_obj_set_pos(marker, point.x - 8, point.y - 8);
            lv_obj_set_style_border_color(marker, lv_color_hex(0x40ef91), 0);
            lv_label_set_text_fmt(coordinate_label, "DOWN  x:%ld y:%ld\nTouches: %lu",
                                  (long)point.x, (long)point.y, (unsigned long)presses);
            if (!was_pressed || now - last_log_tick >= 100) {
                ESP_LOGI(TAG, "%s x=%ld y=%ld", was_pressed ? "move" : "down",
                         (long)point.x, (long)point.y);
                last_log_tick = now;
            }
        }
        last_point = point;
    } else if (was_pressed) {
        /* Keep the last marker visible so the user can compare after lifting. */
        lv_obj_set_style_border_color(marker, lv_color_hex(0xffd45c), 0);
        lv_label_set_text_fmt(coordinate_label, "UP    x:%ld y:%ld\nTouches: %lu",
                              (long)last_point.x, (long)last_point.y, (unsigned long)presses);
        ESP_LOGI(TAG, "up x=%ld y=%ld", (long)last_point.x, (long)last_point.y);
    }
    was_pressed = pressed;
}

static lv_obj_t *make_label(lv_obj_t *parent, const char *text, int32_t y)
{
    lv_obj_t *label = lv_label_create(parent);
    lv_obj_set_width(label, BSP_LCD_H_RES);
    lv_obj_set_pos(label, 0, y);
    lv_obj_set_style_text_align(label, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_color(label, lv_color_hex(0xdce7f2), 0);
    lv_label_set_text(label, text);
    return label;
}

static void make_target(lv_obj_t *parent, int32_t x, int32_t y, const char *name)
{
    lv_obj_t *target = lv_obj_create(parent);
    lv_obj_remove_style_all(target);
    lv_obj_remove_flag(target, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(target, 28, 28);
    lv_obj_set_pos(target, x - 14, y - 14);
    lv_obj_set_style_radius(target, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_border_width(target, 1, 0);
    lv_obj_set_style_border_color(target, lv_color_hex(0x6f8fae), 0);
    lv_obj_t *label = lv_label_create(target);
    lv_label_set_text(label, name);
    lv_obj_set_style_text_color(label, lv_color_hex(0xb8c9da), 0);
    lv_obj_center(label);
}

void touch_coordinates_run(void)
{
    lv_display_t *display = bsp_display_start();
    ESP_ERROR_CHECK(display ? ESP_OK : ESP_FAIL);
    input = bsp_display_get_input_dev();
    ESP_ERROR_CHECK(input ? ESP_OK : ESP_FAIL);
    ESP_ERROR_CHECK(bsp_display_brightness_set(100));
    ESP_ERROR_CHECK(bsp_display_lock(0));

    lv_obj_t *screen = lv_display_get_screen_active(display);
    lv_obj_remove_flag(screen, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_pad_all(screen, 0, 0);
    lv_obj_set_style_bg_color(screen, lv_color_hex(0x101923), 0);
    lv_obj_set_style_bg_opa(screen, LV_OPA_COVER, 0);

    make_label(screen, "TOUCH TEST", 10);
    make_label(screen, "Tap 1-5, then drag", 30);
    make_target(screen, 36, 72, "1");
    make_target(screen, BSP_LCD_H_RES - 36, 72, "2");
    make_target(screen, BSP_LCD_H_RES / 2, BSP_LCD_V_RES / 2, "3");
    make_target(screen, 36, BSP_LCD_V_RES - 72, "4");
    make_target(screen, BSP_LCD_H_RES - 36, BSP_LCD_V_RES - 72, "5");
    coordinate_label = make_label(screen, "Waiting for touch\nTouches: 0", BSP_LCD_V_RES - 42);

    marker = lv_obj_create(screen);
    lv_obj_remove_style_all(marker);
    lv_obj_remove_flag(marker, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(marker, LV_OBJ_FLAG_HIDDEN);
    lv_obj_set_size(marker, 16, 16);
    lv_obj_set_style_radius(marker, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_border_width(marker, 2, 0);
    /* LVGL timer callbacks already run under the adapter's LVGL lock. */
    lv_timer_t *timer = lv_timer_create(poll_touch, 20, NULL);
    ESP_ERROR_CHECK(timer ? ESP_OK : ESP_ERR_NO_MEM);
    bsp_display_unlock();

    ESP_LOGI(TAG, "ready %dx%d; targets=(36,72),(%d,72),(%d,%d),(36,%d),(%d,%d)",
             BSP_LCD_H_RES, BSP_LCD_V_RES, BSP_LCD_H_RES - 36,
             BSP_LCD_H_RES / 2, BSP_LCD_V_RES / 2, BSP_LCD_V_RES - 72,
             BSP_LCD_H_RES - 36, BSP_LCD_V_RES - 72);
    while (true) {
        vTaskDelay(pdMS_TO_TICKS(1000));
    }
}
