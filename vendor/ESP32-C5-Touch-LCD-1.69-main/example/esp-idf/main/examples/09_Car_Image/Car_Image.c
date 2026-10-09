#include "Car_Image.h"

#include "assets/frame_dimensions.h"
#include "bsp/esp-bsp.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "lvgl.h"

extern const uint8_t frame_start[] asm("_binary_toyota_supra_frame001_rgb565_start");
extern const uint8_t frame_end[] asm("_binary_toyota_supra_frame001_rgb565_end");

static const char *TAG = "car_image";
static const lv_image_dsc_t car_frame = {
    .header = {
        .magic = LV_IMAGE_HEADER_MAGIC,
        .cf = LV_COLOR_FORMAT_RGB565,
        .w = CAR_IMAGE_WIDTH,
        .h = CAR_IMAGE_HEIGHT,
        .stride = CAR_IMAGE_WIDTH * 2,
    },
    .data_size = CAR_IMAGE_WIDTH * CAR_IMAGE_HEIGHT * 2,
    .data = frame_start,
};

void car_image_run(void)
{
    ESP_ERROR_CHECK(((uintptr_t)frame_end - (uintptr_t)frame_start) == car_frame.data_size ? ESP_OK : ESP_ERR_INVALID_SIZE);
    lv_display_t *display = bsp_display_start();
    ESP_ERROR_CHECK(display ? ESP_OK : ESP_FAIL);
    ESP_ERROR_CHECK(bsp_display_brightness_set(100));
    ESP_ERROR_CHECK(bsp_display_lock(0));

    lv_obj_t *screen = lv_display_get_screen_active(display);
    lv_obj_remove_flag(screen, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_pad_all(screen, 0, 0);
    lv_obj_set_style_bg_color(screen, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(screen, LV_OPA_COVER, 0);

    lv_obj_t *image = lv_image_create(screen);
    lv_image_set_src(image, &car_frame);
    lv_obj_center(image);

    lv_obj_t *title = lv_label_create(screen);
    lv_label_set_text(title, "TOYOTA SUPRA");
    lv_obj_set_style_text_color(title, lv_color_white(), 0);
    lv_obj_align(title, LV_ALIGN_TOP_MID, 0, 10);
    lv_obj_t *status = lv_label_create(screen);
    lv_label_set_text(status, "FRAME 1 / 360");
    lv_obj_set_style_text_color(status, lv_color_hex(0x8996a6), 0);
    lv_obj_align(status, LV_ALIGN_BOTTOM_MID, 0, -10);
    bsp_display_unlock();

    ESP_LOGI(TAG, "ready source=280x240 frame=%dx%d rgb565_bytes=%lu; static image only",
             CAR_IMAGE_WIDTH, CAR_IMAGE_HEIGHT, (unsigned long)car_frame.data_size);
    while (true) {
        vTaskDelay(pdMS_TO_TICKS(5000));
        ESP_LOGI(TAG, "alive frame=1");
    }
}
