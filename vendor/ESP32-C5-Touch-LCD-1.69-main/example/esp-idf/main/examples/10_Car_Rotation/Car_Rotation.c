#include "Car_Rotation.h"
#include "Frame_Store.h"
#include "View_Control.h"

#include "bsp/esp-bsp.h"
#include "driver/usb_serial_jtag.h"
#include "driver/usb_serial_jtag_vfs.h"
#include "esp_lcd_panel_ops.h"
#include "esp_heap_caps.h"
#include "esp_jpeg_dec.h"
#include "esp_log.h"
#include "esp_rom_crc.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "lvgl.h"
#include <math.h>
#include <stdlib.h>
#include <stdio.h>
#include <fcntl.h>
#include <unistd.h>
#include <string.h>

/* Temporary diagnostic: USB command D exports displayed RGB565 before SPI. */
#define CAR_FRAME_DIAGNOSTICS 1

#define FRAME_BUFFER_BYTES (280 * 240 * 2 + 8192)
#define DRAG_PIXELS_PER_TURN 280.0f
#define TILT_DEGREES_PER_DEGREE 6.0f
#define RAD_TO_DEG 57.2957795f

static const char *TAG = "car_rotation";
static car_frame_store_t store;
static lv_display_t *display;
static lv_indev_t *input;
static lv_obj_t *car_image, *settings, *notice;
static QueueHandle_t frame_queue, imu_queue;
static float phase;
static bool tilt_mode, settings_open, ignore_until_release;
static uint32_t last_requested = UINT32_MAX;
static bool was_pressed;
static const uint8_t *displayed_pixels;
static uint32_t displayed_index;
static uint8_t *spi_snapshot;
static lv_point_t start_point, last_point;
static uint32_t press_started;
static int32_t max_travel;

typedef struct {
    qmi8658_data_t data;
    esp_err_t status;
    int64_t time_us;
} imu_sample_t;
static imu_sample_t sample;
static bool have_sample, filter_ready, calibrated;
static float filtered_tilt, neutral_tilt, gyro_bias, anchor_phase;
static float bias_sum, neutral_sum;
static float calibration_min_tilt, calibration_max_tilt;
static uint32_t calibration_samples;
static int64_t calibration_start, last_imu_time;

static void show_notice(const char *text)
{
    lv_label_set_text(notice, text);
    lv_obj_remove_flag(notice, LV_OBJ_FLAG_HIDDEN);
}

static void request_frame(void)
{
    uint32_t frame = car_frame_index(phase, store.count);
    if (frame != last_requested) {
        xQueueOverwrite(frame_queue, &frame);
        last_requested = frame;
    }
}

static void imu_task(void *argument)
{
    (void)argument;
    qmi8658_dev_t dev = {0};
    imu_sample_t reading = {0};
    /* Use the official BSP bus and documented 0x6B address, without its fatal wrapper. */
    esp_err_t ret = qmi8658_init(&dev, bsp_i2c_get_handle(), QMI8658_ADDRESS_HIGH);
    if (ret == ESP_OK) ret = qmi8658_set_accel_odr(&dev, QMI8658_ACCEL_ODR_125HZ);
    if (ret == ESP_OK) ret = qmi8658_set_gyro_odr(&dev, QMI8658_GYRO_ODR_125HZ);
    if (ret != ESP_OK) {
        reading.status = ret;
        reading.time_us = esp_timer_get_time();
        xQueueOverwrite(imu_queue, &reading);
        ESP_LOGE(TAG, "IMU unavailable: %s; touch remains usable", esp_err_to_name(ret));
        vTaskDelete(NULL);
        return;
    }
    qmi8658_set_accel_unit_mps2(&dev, true);
    qmi8658_set_gyro_unit_rads(&dev, true);
    uint8_t identity = 0;
    qmi8658_get_who_am_i(&dev, &identity);
    ESP_LOGI(TAG, "IMU verified WHO_AM_I=0x%02x; units m/s2 and rad/s", identity);
    int64_t last_log = 0;
    TickType_t wake = xTaskGetTickCount();
    while (true) {
        bool ready = false;
        ret = qmi8658_is_data_ready(&dev, &ready);
        if (ret == ESP_OK && ready) {
            ret = qmi8658_read_sensor_data(&dev, &reading.data);
            reading.status = ret;
            reading.time_us = esp_timer_get_time();
            xQueueOverwrite(imu_queue, &reading);
            if (reading.time_us - last_log > 5000000) {
                ESP_LOGI(TAG, "imu id=0x%02x accel=(%.2f,%.2f,%.2f) gyro=(%.3f,%.3f,%.3f)", identity,
                         reading.data.accelX, reading.data.accelY, reading.data.accelZ,
                         reading.data.gyroX, reading.data.gyroY, reading.data.gyroZ);
                last_log = reading.time_us;
            }
        } else if (ret != ESP_OK) {
            reading.status = ret;
            reading.time_us = esp_timer_get_time();
            xQueueOverwrite(imu_queue, &reading);
        }
        vTaskDelayUntil(&wake, pdMS_TO_TICKS(10));
    }
}

static void update_tilt(void)
{
    if (xQueueReceive(imu_queue, &sample, 0) != pdTRUE) return;
    have_sample = true;
    if (sample.status != ESP_OK) {
        if (tilt_mode) show_notice("IMU error. Select Touch.");
        filter_ready = false;
        calibrated = false;
        calibration_start = 0;
        calibration_samples = 0;
        bias_sum = neutral_sum = 0;
        return;
    }
    const qmi8658_data_t *d = &sample.data;
    const float gravity = sqrtf(d->accelX * d->accelX + d->accelY * d->accelY + d->accelZ * d->accelZ);
    if (!isfinite(gravity) || gravity < 1) return;
    /* The landscape long axis is the board's Y axis. Roll uses gyro X. */
    const float accel_tilt = atan2f(d->accelY, hypotf(d->accelX, d->accelZ)) * RAD_TO_DEG;
    float dt = last_imu_time ? (sample.time_us - last_imu_time) / 1000000.0f : 0;
    last_imu_time = sample.time_us;
    if (!filter_ready || dt <= 0 || dt > 0.1f) {
        filtered_tilt = accel_tilt;
        filter_ready = true;
    } else {
        const float alpha = expf(-dt / 0.35f);
        filtered_tilt = alpha * (filtered_tilt + (d->gyroX - gyro_bias) * RAD_TO_DEG * dt)
                        + (1 - alpha) * accel_tilt;
    }
    if (!tilt_mode || settings_open) return;
    if (!calibrated) {
        const float rate = sqrtf(d->gyroX * d->gyroX + d->gyroY * d->gyroY + d->gyroZ * d->gyroZ);
        /* Measure stationary bias instead of requiring an already-zero gyro. */
        if (calibration_samples) {
            calibration_min_tilt = fminf(calibration_min_tilt, accel_tilt);
            calibration_max_tilt = fmaxf(calibration_max_tilt, accel_tilt);
        }
        if (rate > 1.0f || gravity < 8.0f || gravity > 11.5f ||
            (calibration_samples && calibration_max_tilt - calibration_min_tilt > 1.0f)) {
            calibration_start = 0;
            calibration_samples = 0;
            bias_sum = neutral_sum = 0;
            return;
        }
        if (!calibration_start) {
            calibration_start = sample.time_us;
            calibration_min_tilt = calibration_max_tilt = accel_tilt;
        }
        bias_sum += d->gyroX;
        neutral_sum += accel_tilt;
        calibration_samples++;
        if (sample.time_us - calibration_start >= 2000000 && calibration_samples >= 50) {
            gyro_bias = bias_sum / calibration_samples;
            neutral_tilt = neutral_sum / calibration_samples;
            filtered_tilt = neutral_tilt;
            calibrated = true;
            lv_obj_add_flag(notice, LV_OBJ_FLAG_HIDDEN);
            ESP_LOGI(TAG, "tilt calibrated neutral=%.2f gyro_bias=%.5f samples=%lu",
                     neutral_tilt, gyro_bias, (unsigned long)calibration_samples);
        }
    } else {
        float next = car_wrap_degrees(anchor_phase + (filtered_tilt - neutral_tilt) * TILT_DEGREES_PER_DEGREE);
        if (fabsf(remainderf(next - phase, 360)) >= 0.5f) phase = next;
    }
}

static void select_mode(lv_event_t *event)
{
    tilt_mode = (uintptr_t)lv_event_get_user_data(event) != 0;
    settings_open = false;
    ignore_until_release = true;
    lv_obj_add_flag(settings, LV_OBJ_FLAG_HIDDEN);
    anchor_phase = phase;
    calibrated = false;
    calibration_start = 0;
    calibration_samples = 0;
    bias_sum = neutral_sum = 0;
    if (tilt_mode) {
        show_notice(have_sample && sample.status != ESP_OK ? "IMU error. Select Touch." : "Keep still for 2 seconds");
    } else {
        lv_obj_add_flag(notice, LV_OBJ_FLAG_HIDDEN);
    }
    ESP_LOGI(TAG, "mode=%s frame=%lu", tilt_mode ? "tilt" : "touch", (unsigned long)car_frame_index(phase, store.count) + 1);
}

static void close_settings(lv_event_t *event)
{
    (void)event;
    settings_open = false;
    ignore_until_release = true;
    lv_obj_add_flag(settings, LV_OBJ_FLAG_HIDDEN);
}

static void input_timer(lv_timer_t *timer)
{
    (void)timer;
    update_tilt();
    const bool pressed = lv_indev_get_state(input) == LV_INDEV_STATE_PRESSED;
    lv_point_t point;
    lv_indev_get_point(input, &point);
    if (!pressed) {
        was_pressed = false;
        ignore_until_release = false;
    } else if (!settings_open && !ignore_until_release) {
        if (!was_pressed) {
            start_point = last_point = point;
            press_started = lv_tick_get();
            max_travel = 0;
        } else {
            int32_t travel = abs(point.x - start_point.x) + abs(point.y - start_point.y);
            if (travel > max_travel) max_travel = travel;
            if (max_travel <= 8 && lv_tick_get() - press_started >= 900) {
                settings_open = true;
                lv_obj_remove_flag(settings, LV_OBJ_FLAG_HIDDEN);
                ESP_LOGI(TAG, "settings opened");
            } else if (!tilt_mode) {
                phase = car_drag_degrees(phase, point.x - last_point.x, DRAG_PIXELS_PER_TURN);
            }
            last_point = point;
        }
        was_pressed = true;
    }
    if (!settings_open) request_frame();
}

static void frame_task(void *argument)
{
    (void)argument;
    uint8_t *compressed = heap_caps_malloc(65536, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    uint8_t *pixels[2] = {
        heap_caps_aligned_alloc(16, FRAME_BUFFER_BYTES, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT),
        heap_caps_aligned_alloc(16, FRAME_BUFFER_BYTES, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)
    };
    lv_image_dsc_t images[2] = {0};
    if (!compressed || !pixels[0] || !pixels[1]) {
        ESP_LOGE(TAG, "frame buffers unavailable; PSRAM required");
        bsp_display_lock((uint32_t)-1); show_notice("Frame buffers unavailable"); bsp_display_unlock();
        free(compressed); free(pixels[0]); free(pixels[1]);
        vTaskDelete(NULL); return;
    }
    for (int i = 0; i < 2; i++) {
        images[i].header = (lv_image_header_t){.magic=LV_IMAGE_HEADER_MAGIC, .cf=LV_COLOR_FORMAT_RGB565,
            .w=store.width, .h=store.height, .stride=store.width*2};
        images[i].data = pixels[i];
        images[i].data_size = store.width * store.height * 2;
    }
    unsigned int back = 0;
    uint32_t rendered = 0;
    int64_t last_log = 0;
    uint32_t index;
    while (xQueueReceive(frame_queue, &index, portMAX_DELAY) == pdTRUE) {
        int64_t start = esp_timer_get_time();
        uint32_t length = 0;
        esp_err_t ret = car_frame_store_read(&store, index, compressed, 65536, &length);
        int64_t read_end = esp_timer_get_time();
        jpeg_dec_config_t config = DEFAULT_JPEG_DEC_CONFIG();
        config.output_type = JPEG_PIXEL_FORMAT_RGB565_LE;
        jpeg_dec_handle_t decoder = NULL;
        jpeg_dec_io_t io = {.inbuf=compressed, .inbuf_len=(int)length, .outbuf=pixels[back]};
        jpeg_dec_header_info_t info = {0};
        int buffer_size = 0;
        jpeg_error_t jpeg_ret = JPEG_ERR_FAIL;
        if (ret == ESP_OK) jpeg_ret = jpeg_dec_open(&config, &decoder);
        if (jpeg_ret == JPEG_ERR_OK) jpeg_ret = jpeg_dec_parse_header(decoder, &io, &info);
        if (jpeg_ret == JPEG_ERR_OK && (info.width != store.width || info.height != store.height)) jpeg_ret = JPEG_ERR_INVALID_PARAM;
        if (jpeg_ret == JPEG_ERR_OK) jpeg_ret = jpeg_dec_get_outbuf_len(decoder, &buffer_size);
        if (jpeg_ret == JPEG_ERR_OK && (buffer_size <= 0 || buffer_size > FRAME_BUFFER_BYTES)) jpeg_ret = JPEG_ERR_NO_MEM;
        if (jpeg_ret == JPEG_ERR_OK) jpeg_ret = jpeg_dec_process(decoder, &io);
        if (decoder) jpeg_dec_close(decoder);
        int64_t decode_end = esp_timer_get_time();
        if (ret != ESP_OK || jpeg_ret != JPEG_ERR_OK) {
            ESP_LOGE(TAG, "frame=%lu read=%s jpeg=%d", (unsigned long)index + 1, esp_err_to_name(ret), jpeg_ret);
            bsp_display_lock((uint32_t)-1); show_notice("Frame error; previous view kept"); bsp_display_unlock();
            continue;
        }
        /* Always present the completed frame. Discarding it under continuous
           input starves the display. The single-slot queue supplies latest next. */
        bsp_display_lock((uint32_t)-1);
        lv_image_cache_drop(&images[back]);
        lv_image_set_src(car_image, &images[back]);
        lv_obj_center(car_image);
        lv_obj_invalidate(car_image);
        /* Finish source-buffer reads before that buffer is reused two frames later. */
        displayed_pixels = pixels[back];
        displayed_index = index;
        lv_refr_now(display);
        bsp_display_unlock();
        back ^= 1;
        rendered++;
        int64_t end = esp_timer_get_time();
        if (!last_log || end - last_log >= 1000000) {
            ESP_LOGI(TAG, "render frame=%lu/%lu total_ms=%.1f read_ms=%.1f decode_ms=%.1f display_ms=%.1f rendered=%lu free_psram=%lu",
                     (unsigned long)index + 1, (unsigned long)store.count, (end-start)/1000.0,
                     (read_end-start)/1000.0, (decode_end-read_end)/1000.0, (end-decode_end)/1000.0,
                     (unsigned long)rendered,
                     (unsigned long)heap_caps_get_free_size(MALLOC_CAP_SPIRAM));
            last_log = end;
        }
    }
}

#if CAR_FRAME_DIAGNOSTICS
static esp_err_t diagnostic_draw(lv_display_t *disp, esp_lcd_panel_handle_t panel,
    int x1, int y1, int x2, int y2, const void *pixels, void *context)
{
    (void)disp; (void)context;
    if (spi_snapshot && x1 >= 0 && y1 >= 0 && x2 <= 280 && y2 <= 240) {
        for (int y = y1; y < y2; y++) {
            memcpy(spi_snapshot + (y*280+x1)*2,
                (const uint8_t *)pixels + (y-y1)*(x2-x1)*2, (x2-x1)*2);
        }
    }
    return esp_lcd_panel_draw_bitmap(panel, x1, y1, x2, y2, pixels);
}

static void diagnostic_task(void *argument)
{
    (void)argument;
    usb_serial_jtag_driver_config_t usb_config = {.tx_buffer_size=8192, .rx_buffer_size=256};
    if (!usb_serial_jtag_is_driver_installed()) {
        esp_err_t ret = usb_serial_jtag_driver_install(&usb_config);
        if (ret != ESP_OK) { ESP_LOGW(TAG, "diagnostic USB driver unavailable: %s", esp_err_to_name(ret)); vTaskDelete(NULL); return; }
    }
    usb_serial_jtag_vfs_use_driver();
    /* The IDF no-driver USB backend polls hardware directly. O_NONBLOCK
       checks only the driver ring buffer and sees no bytes without a driver. */
    const int fd = open("/dev/secondary", O_RDONLY);
    if (fd < 0) { ESP_LOGW(TAG, "diagnostic USB input unavailable"); vTaskDelete(NULL); return; }
    const char hex[] = "0123456789abcdef";
    while (true) {
        char command;
        if (read(fd, &command, 1) == 1 && (command == 'D' || command == 'S')) {
            const size_t size = store.width * store.height * 2;
            uint8_t *copy = heap_caps_malloc(size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
            if (!copy) continue;
            bsp_display_lock((uint32_t)-1);
            const bool ready = displayed_pixels != NULL;
            const uint32_t index = displayed_index;
            if (ready) {
                memcpy(copy, command == 'S' ? spi_snapshot : displayed_pixels, size);
                if (command == 'S') {
                    for (size_t i = 0; i < size; i += 2) {
                        uint8_t byte = copy[i]; copy[i] = copy[i+1]; copy[i+1] = byte;
                    }
                }
            }
            bsp_display_unlock();
            if (ready) {
                printf("\nCAR_DUMP_BEGIN frame=%lu width=%lu height=%lu size=%lu crc=%08lx\n",
                    (unsigned long)index + 1, (unsigned long)store.width, (unsigned long)store.height,
                    (unsigned long)size, (unsigned long)esp_rom_crc32_le(0, copy, size));
                for (size_t offset = 0; offset < size; offset += 64) {
                    char line[160];
                    int n = snprintf(line, sizeof(line), "CARPIX:%06lx:", (unsigned long)offset);
                    size_t count = size - offset;
                    if (count > 64) count = 64;
                    for (size_t i = 0; i < count; i++) {
                        line[n++] = hex[copy[offset+i] >> 4];
                        line[n++] = hex[copy[offset+i] & 15];
                    }
                    line[n++] = '\n';
                    fwrite(line, 1, n, stdout);
                    if ((offset % 4096) == 0) vTaskDelay(1);
                }
                printf("CAR_DUMP_END\n");
                fflush(stdout);
            }
            free(copy);
        }
        vTaskDelay(pdMS_TO_TICKS(20));
    }
}
#endif

static void make_button(lv_obj_t *parent, const char *text, int32_t x, int32_t y,
                        lv_event_cb_t callback, void *user_data)
{
    lv_obj_t *button = lv_button_create(parent);
    lv_obj_set_size(button, 96, 38);
    lv_obj_set_pos(button, x, y);
    lv_obj_add_event_cb(button, callback, LV_EVENT_CLICKED, user_data);
    lv_obj_t *label = lv_label_create(button);
    lv_label_set_text(label, text);
    lv_obj_center(label);
}

void car_rotation_run(void)
{
    car_control_selftest();
    bsp_display_cfg_t config = BSP_DISPLAY_CFG_ROT(ESP_LV_ADAPTER_DEFAULT_CONFIG(), ESP_LV_ADAPTER_ROTATE_90);
    display = bsp_display_start_with_config(&config);
    ESP_ERROR_CHECK(display ? ESP_OK : ESP_FAIL);
    input = bsp_display_get_input_dev();
    ESP_ERROR_CHECK(input ? ESP_OK : ESP_FAIL);
    ESP_ERROR_CHECK(bsp_display_brightness_set(100));
    ESP_LOGI(TAG, "landscape display=%ldx%ld", (long)lv_display_get_horizontal_resolution(display),
             (long)lv_display_get_vertical_resolution(display));
    ESP_ERROR_CHECK(bsp_display_lock((uint32_t)-1));
    lv_obj_t *screen = lv_display_get_screen_active(display);
    lv_obj_remove_flag(screen, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_bg_color(screen, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(screen, LV_OPA_COVER, 0);
    lv_obj_set_style_pad_all(screen, 0, 0);
    car_image = lv_image_create(screen);
    notice = lv_label_create(screen);
    lv_obj_set_width(notice, 280);
    lv_obj_set_style_text_align(notice, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_color(notice, lv_color_white(), 0);
    lv_obj_align(notice, LV_ALIGN_TOP_MID, 0, 8);
    show_notice("Checking material...");
    settings = lv_obj_create(screen);
    lv_obj_set_size(settings, 256, 188);
    lv_obj_set_style_bg_color(settings, lv_color_hex(0x152331), 0);
    lv_obj_remove_flag(settings, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_center(settings);
    lv_obj_t *label = lv_label_create(settings);
    lv_label_set_text(label, "CONTROL MODE");
    lv_obj_set_style_text_color(label, lv_color_white(), 0);
    lv_obj_align(label, LV_ALIGN_TOP_MID, 0, 0);
    make_button(settings, "Touch", 0, 40, select_mode, NULL);
    make_button(settings, "Tilt", 114, 40, select_mode, (void *)1);
    make_button(settings, "Close", 56, 104, close_settings, NULL);
    lv_obj_add_flag(settings, LV_OBJ_FLAG_HIDDEN);
    bsp_display_unlock();
    esp_err_t ret = car_frame_store_open(&store);
    if (ret != ESP_OK) {
        bsp_display_lock((uint32_t)-1); show_notice("No valid material. Load pack."); bsp_display_unlock();
        return;
    }
    frame_queue = xQueueCreate(1, sizeof(uint32_t));
#if CAR_FRAME_DIAGNOSTICS
    spi_snapshot = heap_caps_calloc(1, store.width*store.height*2, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    ESP_ERROR_CHECK(spi_snapshot ? ESP_OK : ESP_ERR_NO_MEM);
    const esp_lv_adapter_draw_bitmap_callbacks_t callbacks = {.custom_draw_bitmap=diagnostic_draw};
    ESP_ERROR_CHECK(esp_lv_adapter_set_draw_bitmap_callbacks(display, &callbacks, NULL));
#endif
    imu_queue = xQueueCreate(1, sizeof(imu_sample_t));
    ESP_ERROR_CHECK(frame_queue && imu_queue ? ESP_OK : ESP_ERR_NO_MEM);
    bsp_display_lock((uint32_t)-1);
    lv_obj_add_flag(notice, LV_OBJ_FLAG_HIDDEN);
    ESP_ERROR_CHECK(lv_timer_create(input_timer, 20, NULL) ? ESP_OK : ESP_ERR_NO_MEM);
    bsp_display_unlock();
    ESP_ERROR_CHECK(xTaskCreate(frame_task, "car_frames", 8192, NULL, 4, NULL) == pdPASS ? ESP_OK : ESP_ERR_NO_MEM);
    ESP_ERROR_CHECK(xTaskCreate(imu_task, "car_imu", 4096, NULL, 3, NULL) == pdPASS ? ESP_OK : ESP_ERR_NO_MEM);
#if CAR_FRAME_DIAGNOSTICS
    ESP_ERROR_CHECK(xTaskCreate(diagnostic_task, "car_dump", 4096, NULL, 2, NULL) == pdPASS ? ESP_OK : ESP_ERR_NO_MEM);
#endif
    ESP_LOGI(TAG, "ready touch + tilt; hold still press 900ms for settings; pixels_per_turn=280 tilt_gain=6");
    while (true) vTaskDelay(pdMS_TO_TICKS(1000));
}
