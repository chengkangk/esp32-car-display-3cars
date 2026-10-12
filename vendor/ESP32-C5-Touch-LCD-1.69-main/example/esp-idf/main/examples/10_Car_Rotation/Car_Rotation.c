#include "Car_Rotation.h"
#include "Frame_Store.h"
#include "View_Control.h"

#include "bsp/esp-bsp.h"
#include "driver/usb_serial_jtag.h"
#include "driver/usb_serial_jtag_vfs.h"
#include "esp_lcd_panel_ops.h"
#include "esp_lcd_panel_io.h"
#include "esp_heap_caps.h"
#include "esp_jpeg_dec.h"
#include "esp_log.h"
#include "esp_rom_crc.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "lvgl.h"
#include <math.h>
#include <stdlib.h>
#include <stdio.h>
#include <fcntl.h>
#include <unistd.h>
#include <string.h>

/* Temporary diagnostic: USB command D exports displayed RGB565 before SPI. */
#define CAR_FRAME_DIAGNOSTICS 0

#define FRAME_BUFFER_BYTES (280 * 240 * 2 + 8192)
#define DRAG_PIXELS_PER_TURN 280.0f
#define TILT_DEGREES_PER_DEGREE 6.0f
#define AUTO_SECONDS_PER_TURN 15.0f
#define DIRECT_ROWS 48
#define FRAME_CACHE_COUNT 6
#define AUTO_PRESENT_US 33333
#define RAD_TO_DEG 57.2957795f

static const char *TAG = "car_rotation";
static car_frame_store_t store;
static lv_display_t *display;
static lv_indev_t *input;
static lv_obj_t *car_image, *settings, *notice, *mode_label;
static QueueHandle_t frame_queue, imu_queue;
typedef struct { uint32_t index; bool automatic; } frame_request_t;
static float phase;
typedef enum { CAR_MODE_TOUCH, CAR_MODE_TILT, CAR_MODE_AUTO } car_mode_t;
static car_mode_t mode = CAR_MODE_AUTO;
static bool settings_open, ignore_until_release;
static int64_t last_auto_time;
static uint32_t last_requested = UINT32_MAX;
static bool was_pressed;
static const uint8_t *displayed_pixels;
static uint32_t displayed_index;
#if CAR_FRAME_DIAGNOSTICS
static uint8_t *spi_snapshot;
#endif
static const lv_image_dsc_t *displayed_image;
static uint8_t *dma_strip;
typedef struct {
    uint8_t *pixels;
    lv_image_dsc_t image;
    uint32_t index, readers;
    bool ready, decoding;
} cached_frame_t;
static cached_frame_t cache[FRAME_CACHE_COUNT];
static SemaphoreHandle_t cache_lock;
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
    uint32_t frame = mode == CAR_MODE_AUTO ? car_auto_pair(phase, store.count).first : car_frame_index(phase, store.count);
    if (frame != last_requested) {
        const frame_request_t request = {frame, mode == CAR_MODE_AUTO};
        xQueueOverwrite(frame_queue, &request);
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
        if (mode == CAR_MODE_TILT) show_notice("IMU error. Select Touch.");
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
    if (mode != CAR_MODE_TILT || settings_open) return;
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
    mode = (car_mode_t)(uintptr_t)lv_event_get_user_data(event);
    last_auto_time = esp_timer_get_time();
    lv_label_set_text(mode_label, mode == CAR_MODE_AUTO ? "CONTROL: AUTO" :
                                 mode == CAR_MODE_TILT ? "CONTROL: TILT" : "CONTROL: TOUCH");
    settings_open = false;
    ignore_until_release = true;
    lv_obj_add_flag(settings, LV_OBJ_FLAG_HIDDEN);
    last_requested = UINT32_MAX;
    anchor_phase = phase;
    calibrated = false;
    calibration_start = 0;
    calibration_samples = 0;
    bias_sum = neutral_sum = 0;
    if (mode == CAR_MODE_TILT) {
        show_notice(have_sample && sample.status != ESP_OK ? "IMU error. Select Touch." : "Keep still for 2 seconds");
    } else {
        lv_obj_add_flag(notice, LV_OBJ_FLAG_HIDDEN);
    }
    ESP_LOGI(TAG, "mode=%s frame=%lu", mode == CAR_MODE_AUTO ? "auto" :
             mode == CAR_MODE_TILT ? "tilt" : "touch", (unsigned long)car_frame_index(phase, store.count) + 1);
}

static void close_settings(lv_event_t *event)
{
    (void)event;
    settings_open = false;
    last_auto_time = esp_timer_get_time();
    ignore_until_release = true;
    lv_obj_add_flag(settings, LV_OBJ_FLAG_HIDDEN);
    last_requested = UINT32_MAX;
}

static void input_timer(lv_timer_t *timer)
{
    (void)timer;
    update_tilt();
    const bool pressed = lv_indev_get_state(input) == LV_INDEV_STATE_PRESSED;
    const int64_t now = esp_timer_get_time();
    const float auto_elapsed = last_auto_time ? (now - last_auto_time) / 1000000.0f : 0;
    /* Refresh even while paused: release/close never replays elapsed paused time. */
    last_auto_time = now;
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
                ignore_until_release = true;
                lv_indev_wait_release(input);
                if (displayed_image) lv_image_set_src(car_image, displayed_image);
                lv_obj_remove_flag(settings, LV_OBJ_FLAG_HIDDEN);
                ESP_LOGI(TAG, "settings opened");
            } else if (mode == CAR_MODE_TOUCH) {
                phase = car_drag_degrees(phase, point.x - last_point.x, DRAG_PIXELS_PER_TURN);
            }
            last_point = point;
        }
        was_pressed = true;
    }
    if (!settings_open) {
        if (mode == CAR_MODE_AUTO && !pressed && !ignore_until_release) {
            phase = car_auto_degrees(phase, auto_elapsed, AUTO_SECONDS_PER_TURN);
        }
        request_frame();
    }
}

/* SPI hardware already applies landscape orientation. Send decoded pixels
   directly while no UI overlay is visible, avoiding an extra LVGL image copy.
   DMA strips live in internal RAM and are reused only after SPI completion. */
static esp_err_t present_direct(const uint8_t *pixels, const uint8_t *previous, uint32_t weight)
{
    esp_lcd_panel_handle_t panel = bsp_display_get_panel_handle();
    esp_lcd_panel_io_handle_t io = bsp_display_get_panel_io_handle();
    esp_err_t ret = esp_lcd_panel_io_tx_param(io, -1, NULL, 0);
    if (ret != ESP_OK) return ret;
    for (uint32_t y = 0; y < store.height; y += DIRECT_ROWS) {
        uint32_t rows = store.height - y;
        if (rows > DIRECT_ROWS) rows = DIRECT_ROWS;
        const size_t offset = y * store.width * 2;
        const size_t size = rows * store.width * 2;
        for (size_t i = 0; i < size; i += 2) {
            uint16_t color = ((const uint16_t *)(pixels + offset))[i / 2];
            if (previous) {
                const uint16_t old = ((const uint16_t *)(previous + offset))[i / 2];
                color = car_blend_rgb565(old, color, weight);
            }
            dma_strip[i] = color >> 8;
            dma_strip[i + 1] = color & 0xff;
        }
#if CAR_FRAME_DIAGNOSTICS
        memcpy(spi_snapshot + offset, dma_strip, size);
#endif
        ret = esp_lcd_panel_draw_bitmap(panel, 0, y, store.width, y + rows, dma_strip);
        if (ret != ESP_OK) return ret;
        ret = esp_lcd_panel_io_tx_param(io, -1, NULL, 0);
        if (ret != ESP_OK) return ret;
    }
    return ESP_OK;
}

/* Metadata is protected separately from LVGL. Decoding never holds either
   lock; the renderer pins its source buffers until the SPI transfer ends. */
static int cache_find(uint32_t index)
{
    for (int i = 0; i < FRAME_CACHE_COUNT; i++) {
        if (cache[i].ready && cache[i].index == index) return i;
    }
    return -1;
}

static void present_task(void *argument)
{
    (void)argument;
    int64_t deadline = esp_timer_get_time();
    int64_t log_start = deadline, last_present = 0;
    uint32_t presented = 0, misses = 0;
    int64_t min_interval = INT64_MAX, max_interval = 0;
    while (true) {
        deadline += AUTO_PRESENT_US;
        bsp_display_lock((uint32_t)-1);
        if (!settings_open && lv_obj_has_flag(notice, LV_OBJ_FLAG_HIDDEN)) {
            car_auto_pair_t pair = mode == CAR_MODE_AUTO ? car_auto_pair(phase, store.count) :
                (car_auto_pair_t){car_frame_index(phase, store.count), car_frame_index(phase, store.count), 0};
            xSemaphoreTake(cache_lock, portMAX_DELAY);
            int first = cache_find(pair.first);
            int second = cache_find(pair.second);
            /* Hold the previous complete view until both endpoints are ready. */
            bool ready = first >= 0 && (pair.weight == 0 || second >= 0);
            if (ready) {
                cache[first].readers++;
                if (second >= 0 && second != first) cache[second].readers++;
            }
            xSemaphoreGive(cache_lock);
            if (ready && (mode == CAR_MODE_AUTO || displayed_pixels != cache[first].pixels)) {
                int64_t begin = esp_timer_get_time();
                esp_err_t ret = present_direct(pair.weight ? cache[second].pixels : cache[first].pixels,
                                              pair.weight ? cache[first].pixels : NULL, pair.weight);
                if (ret == ESP_OK) {
                    xSemaphoreTake(cache_lock, portMAX_DELAY);
                    displayed_pixels = cache[first].pixels;
                    displayed_image = &cache[first].image;
                    displayed_index = pair.first;
                    xSemaphoreGive(cache_lock);
                    presented++;
                    if (last_present) {
                        int64_t interval = begin - last_present;
                        if (interval < min_interval) min_interval = interval;
                        if (interval > max_interval) max_interval = interval;
                    }
                    last_present = begin;
                } else {
                    ESP_LOGE(TAG, "LCD write failed: %s", esp_err_to_name(ret));
                    show_notice("Display error; retrying");
                }
            } else if (!ready) misses++;
            if (ready) {
                xSemaphoreTake(cache_lock, portMAX_DELAY);
                cache[first].readers--;
                if (second >= 0 && second != first) cache[second].readers--;
                xSemaphoreGive(cache_lock);
            }
        }
        bsp_display_unlock();
        int64_t now = esp_timer_get_time();
        if (now - log_start >= 2000000) {
            ESP_LOGI(TAG, "paced fps=%.1f interval_ms=%.1f..%.1f cache_misses=%lu frame=%lu free_psram=%lu",
                     presented * 1000000.0 / (now - log_start),
                     min_interval == INT64_MAX ? 0 : min_interval / 1000.0, max_interval / 1000.0,
                     (unsigned long)misses, (unsigned long)displayed_index + 1,
                     (unsigned long)heap_caps_get_free_size(MALLOC_CAP_SPIRAM));
            presented = misses = 0;
            min_interval = INT64_MAX; max_interval = 0; log_start = now;
        }
        now = esp_timer_get_time();
        /* Drop missed presentation deadlines, never burst stale display ticks. */
        if (deadline <= now) deadline = now + 1000;
        uint32_t wait_ms = (uint32_t)((deadline - now + 999) / 1000);
        vTaskDelay(pdMS_TO_TICKS(wait_ms ? wait_ms : 1));
    }
}

static void frame_task(void *argument)
{
    (void)argument;
    uint32_t compressed_capacity = 0;
    for (uint32_t i = 0; i < store.count; i++) {
        if (store.entries[i].size > compressed_capacity) compressed_capacity = store.entries[i].size;
    }
    uint8_t *compressed = heap_caps_malloc(compressed_capacity, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    if (!compressed) compressed = heap_caps_malloc(compressed_capacity, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    dma_strip = heap_caps_malloc(280 * DIRECT_ROWS * 2, MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA);
    bool allocated = compressed && dma_strip;
    for (int i = 0; i < FRAME_CACHE_COUNT; i++) {
        cache[i].pixels = heap_caps_aligned_alloc(16, FRAME_BUFFER_BYTES, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        allocated = allocated && cache[i].pixels;
        cache[i].image.header = (lv_image_header_t){.magic=LV_IMAGE_HEADER_MAGIC, .cf=LV_COLOR_FORMAT_RGB565,
            .w=store.width, .h=store.height, .stride=store.width*2};
        cache[i].image.data = cache[i].pixels;
        cache[i].image.data_size = store.width * store.height * 2;
    }
    if (!allocated) {
        ESP_LOGE(TAG, "frame cache unavailable; PSRAM required");
        bsp_display_lock((uint32_t)-1); show_notice("Frame buffers unavailable"); bsp_display_unlock();
        free(compressed); free(dma_strip);
        for (int i = 0; i < FRAME_CACHE_COUNT; i++) free(cache[i].pixels);
        vTaskDelete(NULL); return;
    }
    ESP_ERROR_CHECK(xTaskCreate(present_task, "car_present", 4096, NULL, 5, NULL) == pdPASS ? ESP_OK : ESP_ERR_NO_MEM);
    uint32_t decoded = 0;
    int64_t last_log = 0;
    while (true) {
        uint32_t wanted[4], wanted_count = 1;
        frame_request_t request;
        if (xQueuePeek(frame_queue, &request, portMAX_DELAY) != pdTRUE) continue;
        /* The input timer publishes a latest-only target. Prefetch must not
           wait for the display lock while SPI is transmitting. */
        wanted[0] = request.index;
        if (request.automatic) {
            wanted_count = 4;
            for (int i = 1; i < 4; i++) {
                uint32_t next = wanted[i-1] + 2;
                wanted[i] = next >= store.count ? 0 : next;
            }
        }
        int slot = -1;
        uint32_t index = 0;
        xSemaphoreTake(cache_lock, portMAX_DELAY);
        for (uint32_t n = 0; n < wanted_count; n++) {
            if (cache_find(wanted[n]) >= 0) continue;
            index = wanted[n];
            for (int i = 0; i < FRAME_CACHE_COUNT; i++) {
                if (cache[i].readers || cache[i].decoding || cache[i].pixels == displayed_pixels) continue;
                bool needed = false;
                for (uint32_t k = 0; k < wanted_count; k++) {
                    if (cache[i].ready && cache[i].index == wanted[k]) needed = true;
                }
                if (!needed) { slot = i; break; }
            }
            break;
        }
        if (slot >= 0) { cache[slot].ready = false; cache[slot].decoding = true; }
        xSemaphoreGive(cache_lock);
        if (slot < 0) { vTaskDelay(pdMS_TO_TICKS(2)); continue; }
        int64_t start = esp_timer_get_time();
        uint32_t length = 0;
        esp_err_t ret = car_frame_store_read(&store, index, compressed, compressed_capacity, &length);
        jpeg_dec_config_t config = DEFAULT_JPEG_DEC_CONFIG();
        config.output_type = JPEG_PIXEL_FORMAT_RGB565_LE;
        jpeg_dec_handle_t decoder = NULL;
        jpeg_dec_io_t io = {.inbuf=compressed, .inbuf_len=(int)length, .outbuf=cache[slot].pixels};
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
        xSemaphoreTake(cache_lock, portMAX_DELAY);
        cache[slot].decoding = false;
        cache[slot].index = index;
        cache[slot].ready = ret == ESP_OK && jpeg_ret == JPEG_ERR_OK;
        xSemaphoreGive(cache_lock);
        if (ret != ESP_OK || jpeg_ret != JPEG_ERR_OK) {
            ESP_LOGE(TAG, "frame=%lu read=%s jpeg=%d", (unsigned long)index + 1, esp_err_to_name(ret), jpeg_ret);
            bsp_display_lock((uint32_t)-1); show_notice("Frame error; previous view kept"); bsp_display_unlock();
        } else decoded++;
        int64_t end = esp_timer_get_time();
        if (!last_log || end - last_log >= 2000000) {
            ESP_LOGI(TAG, "prefetch frame=%lu decode_ms=%.1f decoded=%lu", (unsigned long)index + 1,
                     (end-start)/1000.0, (unsigned long)decoded);
            last_log = end;
        }
        vTaskDelay(1);
    }
}

static esp_err_t diagnostic_draw(lv_display_t *disp, esp_lcd_panel_handle_t panel,
    int x1, int y1, int x2, int y2, const void *pixels, void *context)
{
    (void)disp; (void)context;
    /* Hidden settings can invalidate the LVGL background. Keep the directly
       presented car instead of flushing a stale/empty LVGL image over it. */
    if (displayed_pixels && !settings_open && lv_obj_has_flag(notice, LV_OBJ_FLAG_HIDDEN)) {
        return ESP_ERR_NOT_ALLOWED;
    }
#if CAR_FRAME_DIAGNOSTICS
    if (spi_snapshot && x1 >= 0 && y1 >= 0 && x2 <= 280 && y2 <= 240) {
        for (int y = y1; y < y2; y++) {
            memcpy(spi_snapshot + (y*280+x1)*2,
                (const uint8_t *)pixels + (y-y1)*(x2-x1)*2, (x2-x1)*2);
        }
    }
#endif
    return esp_lcd_panel_draw_bitmap(panel, x1, y1, x2, y2, pixels);
}

#if CAR_FRAME_DIAGNOSTICS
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
    /* Keep GUI DMA bounce allocations bounded while animation uses internal RAM. */
    ESP_ERROR_CHECK(bsp_display_set_partial_mode(true, 40));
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
    mode_label = lv_label_create(settings);
    lv_label_set_text(mode_label, "CONTROL: AUTO");
    lv_obj_set_style_text_color(mode_label, lv_color_white(), 0);
    lv_obj_align(mode_label, LV_ALIGN_TOP_MID, 0, 0);
    make_button(settings, "Auto", 0, 40, select_mode, (void *)(uintptr_t)CAR_MODE_AUTO);
    make_button(settings, "Touch", 114, 40, select_mode, (void *)(uintptr_t)CAR_MODE_TOUCH);
    make_button(settings, "Tilt", 0, 94, select_mode, (void *)(uintptr_t)CAR_MODE_TILT);
    make_button(settings, "Close", 114, 94, close_settings, NULL);
    lv_obj_add_flag(settings, LV_OBJ_FLAG_HIDDEN);
    bsp_display_unlock();
    esp_err_t ret = car_frame_store_open(&store);
    if (ret != ESP_OK) {
        bsp_display_lock((uint32_t)-1); show_notice("No valid material. Load pack."); bsp_display_unlock();
        return;
    }
    frame_queue = xQueueCreate(1, sizeof(frame_request_t));
    cache_lock = xSemaphoreCreateMutex();
#if CAR_FRAME_DIAGNOSTICS
    spi_snapshot = heap_caps_calloc(1, store.width*store.height*2, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    ESP_ERROR_CHECK(spi_snapshot ? ESP_OK : ESP_ERR_NO_MEM);
#endif
    const esp_lv_adapter_draw_bitmap_callbacks_t callbacks = {.custom_draw_bitmap=diagnostic_draw};
    ESP_ERROR_CHECK(esp_lv_adapter_set_draw_bitmap_callbacks(display, &callbacks, NULL));
    imu_queue = xQueueCreate(1, sizeof(imu_sample_t));
    ESP_ERROR_CHECK(frame_queue && imu_queue && cache_lock ? ESP_OK : ESP_ERR_NO_MEM);
    bsp_display_lock((uint32_t)-1);
    lv_obj_add_flag(notice, LV_OBJ_FLAG_HIDDEN);
    last_auto_time = esp_timer_get_time();
    ESP_ERROR_CHECK(lv_timer_create(input_timer, 20, NULL) ? ESP_OK : ESP_ERR_NO_MEM);
    bsp_display_unlock();
    ESP_ERROR_CHECK(xTaskCreate(frame_task, "car_frames", 8192, NULL, 4, NULL) == pdPASS ? ESP_OK : ESP_ERR_NO_MEM);
    ESP_ERROR_CHECK(xTaskCreate(imu_task, "car_imu", 4096, NULL, 3, NULL) == pdPASS ? ESP_OK : ESP_ERR_NO_MEM);
#if CAR_FRAME_DIAGNOSTICS
    ESP_ERROR_CHECK(xTaskCreate(diagnostic_task, "car_dump", 4096, NULL, 2, NULL) == pdPASS ? ESP_OK : ESP_ERR_NO_MEM);
#endif
    ESP_LOGI(TAG, "ready mode=auto seconds_per_turn=%.1f; touch + tilt available; hold still press 900ms for settings; pixels_per_turn=280 tilt_gain=6", AUTO_SECONDS_PER_TURN);
    while (true) vTaskDelay(pdMS_TO_TICKS(1000));
}
