#include "CarDisplay.hpp"
#include "CarPack.hpp"
#include "CarViewControl.hpp"
#include "CarMotionControl.hpp"
#include "CarMotionFilter.hpp"
#include "CarMotionTiming.hpp"
#include "CarAutoSchedule.hpp"
#include "CarMotionFramePolicy.hpp"
#include "CarFrameCache.hpp"
#include "CarReadPipeline.hpp"
#include "CarCodecBench.hpp"
#include "CarQoi565.hpp"
#include "ScreenPower.hpp"
#include <algorithm>
#include <new>
#include <cmath>
#include <memory>
#include "bsp/esp-bsp.h"
#include "qmi8658.h"
#include "esp_heap_caps.h"
#include "esp_jpeg_dec.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "systems/phone/esp_brookesia_phone.hpp"
#include "freertos/task.h"
extern "C" esp_err_t bsp_car_set_landscape_gap(bool landscape);
extern "C" int bsp_car_get_awake_brightness(void);
extern const lv_image_dsc_t car_launcher_icon;

namespace esp_brookesia::apps {
namespace {
constexpr size_t FRAME_INPUT_CAPACITY = CarPack::QOI_MAX_FRAME_BYTES;
constexpr size_t PIXEL_CAPACITY = 2 * 1024 * 1024;
const char *TAG = "car_app";
constexpr uint32_t SETTINGS_BG = 0x000000;
constexpr uint32_t SETTINGS_ACCENT = 0xB3FA33;
constexpr uint32_t SETTINGS_MUTED = 0x587218;
const char *benchmarkName(unsigned mode) {
    if (mode == 8) return "MOTION_QOI_40";
    if (mode == 9) return "MOTION_QOI_80";
    if (mode == 6) return "SD_QOI";
    if (mode == 7) return "SD_QOI_REVERSE";
    return mode == 1 ? "RAM_RGB565" : mode == 3 ? "SD_JPEG_REVERSE" :
           mode == 4 ? "SD_CACHE_BOUNCE" : "SD_JPEG";
}
}

CarDisplay *CarDisplay::requestInstance()
{
    static CarDisplay *instance = new (std::nothrow) CarDisplay();
    return instance;
}
CarDisplay::CarDisplay() : App(
    systems::base::App::Config::SIMPLE_CONSTRUCTOR("Car Display", &car_launcher_icon, true),
    [] { auto config = App::Config::SIMPLE_CONSTRUCTOR(nullptr, false, false);
         config.flags.enable_navigation_gesture = false; return config; }()) {}

bool CarDisplay::init()
{
    if (!_signal) _signal = xSemaphoreCreateBinary();
    if (!_recycled) _recycled = xQueueCreate(3, sizeof(Frame *));
    return _signal != nullptr && _recycled != nullptr;
}
bool CarDisplay::deinit()
{
    if (!close()) return false;
    if (_signal) { vSemaphoreDelete(_signal); _signal = nullptr; }
    if (_recycled) { vQueueDelete(_recycled); _recycled = nullptr; }
    return true;
}
bool CarDisplay::run()
{
    if (!_stopped.load() || _root || !init()) return false;
    ESP_LOGI(TAG, "Entering SD car app; default Touch; strip landscape, tap controls, no autoplay");
    _stop.store(false); _paused.store(false); _count.store(0); _touch_trace.store(false);
    _codec_requested.store(false); _codec_running.store(false); _codec_cancel.store(false);
    _requested.store(0); _epoch.fetch_add(1);
    _latest_requested.store(0); _previous_request = UINT32_MAX; _prefetch_direction.store(1);
    _tilt.store(false); _motion_error.store(ESP_OK);
    _motion_rate_milli.store(0);
    _motion_presented_view.store(0);
    _presented_epoch.store(UINT32_MAX);
    _selected = 0; _front = 0; _dragging = false; _drag_pixels = 0;
    _inertia.cancel(); _auto_running = false;
    _auto_codec.store(0); _auto_codec_busy.store(false); _auto_compare_pending.store(false); _auto_diag_status.store(0);
    _auto_prepare_active.store(false); clearAutoReady();
    _auto_control.reset(lv_tick_get());
    _ui_was_gated = false;
    _force_full = true;
    _cycle_tick = lv_tick_get();
    _stats_tick = _cycle_tick; _displayed = 0;
    car_perf_snapshot(&_perf_previous);
    while (xSemaphoreTake(_signal, 0) == pdTRUE) {}

    lv_display_t *display = lv_display_get_default();
    _previous_rotation = lv_display_get_rotation(display);
    lv_display_set_rotation(display, LV_DISPLAY_ROTATION_270);
    ESP_ERROR_CHECK(bsp_car_set_landscape_gap(true));
    const int width = lv_display_get_horizontal_resolution(display);
    const int height = lv_display_get_vertical_resolution(display);
    // LVGL rotates each flush strip; the physical panel keeps its factory scan.
    _root = lv_obj_create(lv_screen_active());
    lv_obj_remove_style_all(_root);
    lv_obj_set_size(_root, width, height);
    lv_obj_center(_root);
    lv_obj_set_style_bg_color(_root, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(_root, LV_OPA_COVER, 0);
    lv_obj_remove_flag(_root, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_remove_flag(_root, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_flag(_root, LV_OBJ_FLAG_PRESS_LOCK);
    lv_obj_add_event_cb(_root, touchCallback, LV_EVENT_ALL, this);
    for (auto &image : _image) {
        image = lv_image_create(_root);
        lv_obj_center(image);
        lv_obj_remove_flag(image, LV_OBJ_FLAG_CLICKABLE);
    }
    lv_obj_add_flag(_image[1], LV_OBJ_FLAG_HIDDEN);
    _status = lv_label_create(_root);
    lv_obj_set_width(_status, width - 30);
    lv_obj_set_style_text_align(_status, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_color(_status, lv_color_white(), 0);
    lv_label_set_text(_status, "Checking car material...");
    lv_obj_center(_status);
    createControls(width, height);
    showControls(false);
    _timer = lv_timer_create(timerCallback, 16, this);

    _stopped.store(false);
    if (xTaskCreatePinnedToCore(workerTask, "car_decode", 12 * 1024, this, 3, nullptr, 1) != pdPASS) {
        _stopped.store(true);
        lv_label_set_text(_status, "Not enough memory to start car viewer");
    }
    // Auto is driven by gestures and the GUI timer; no IMU task is started.
    _motion_stopped.store(true);
    return true;
}
bool CarDisplay::back() { return notifyCoreClosed(); }
bool CarDisplay::pause()
{
    car_auto_profile_cancel(lv_tick_get());
    if (_auto_compare_pending.exchange(false)) _auto_diag_status.store(4);
    _inertia.cancel(); _dragging = false;
    _auto_prepare_active.store(false); clearAutoReady();
    if (_touch_trace.exchange(false)) car_motion_trace_stop();
    if (_tilt.load()) _epoch.fetch_add(1);
    _paused.store(true);
    if (_timer) lv_timer_pause(_timer);
    return true;
}
bool CarDisplay::resume()
{
    _force_full = true;
    _presented_epoch.store(UINT32_MAX);
    _cycle_tick = lv_tick_get();
    resetAutoInput();
    _paused.store(false);
    if (_timer) lv_timer_resume(_timer);
    requestFrame(_selected);
    return true;
}
bool CarDisplay::close()
{
    car_auto_profile_cancel(lv_tick_get());
    if (_auto_compare_pending.exchange(false)) _auto_diag_status.store(4);
    _inertia.cancel(); _dragging = false;
    _touch_trace.store(false);
    car_motion_trace_stop();
    _stop.store(true);
    _auto_prepare_active.store(false);
    if (_signal) xSemaphoreGive(_signal);
    const TickType_t started = xTaskGetTickCount();
    while (!_stopped.load() || !_motion_stopped.load()) {
        if (xTaskGetTickCount() - started >= pdMS_TO_TICKS(3000)) {
            ESP_LOGE(TAG, "Worker close timed out; retaining owned resources");
            return false;
        }
        vTaskDelay(1);
    }
    releaseUi();
    lv_display_set_rotation(lv_display_get_default(), _previous_rotation);
    ESP_ERROR_CHECK(bsp_car_set_landscape_gap(false));
    freePending(_pending.exchange(nullptr));
    clearAutoReady();
    Frame *recycled = nullptr;
    while (_recycled && xQueueReceive(_recycled, &recycled, 0) == pdTRUE) {
        recycled->owner = nullptr; recycled->references.store(1); freeFrame(recycled);
    }
    _count.store(0);
    ESP_LOGI(TAG, "Car app closed; worker and image buffers released");
    return true;
}
void CarDisplay::releaseUi()
{
    portENTER_CRITICAL(&_comparison_lock);
    _comparison_frame = nullptr;
    portEXIT_CRITICAL(&_comparison_lock);
    lv_image_cache_drop(&_display_image);
    _benchmark.store(0);
    if (_timer) { lv_timer_delete(_timer); _timer = nullptr; }
    if (_root && lv_obj_is_valid(_root)) lv_obj_delete(_root);
    _root = _status = _overlay = _motion_button = _touch_button = nullptr;
    _brightness_slider = _brightness_label = nullptr;
    _controls_visible.store(false);
    for (int i = 0; i < 2; ++i) {
        _image[i] = nullptr;
        if (_shown[i]) lv_image_cache_drop(&_shown[i]->image);
        freeFrame(_shown[i]); _shown[i] = nullptr;
    }
    for (auto &frame : _ram) {
        if (frame) lv_image_cache_drop(&frame->image);
        freeFrame(frame); frame = nullptr;
    }
}
void CarDisplay::freeFrame(Frame *frame)
{
    if (!frame) return;
    if (frame->references.fetch_sub(1, std::memory_order_acq_rel) != 1) return;
    if (frame->owner && xQueueSend(frame->owner->_recycled, &frame, 0) == pdTRUE) return;
    heap_caps_free(frame->pixels);
    delete frame;
}
void CarDisplay::freePending(Pending *pending)
{
    if (!pending) return;
    freeFrame(pending->base);
    freeFrame(pending->frame);
    delete pending;
}
void CarDisplay::resetAutoInput(uint32_t anchor)
{
    car_auto_profile_cancel(lv_tick_get());
    // Resume from the picture actually shown, without accumulating hidden time.
    _auto_prepare_active.store(false);
    clearAutoReady();
    const uint32_t now = lv_tick_get();
    _auto_starved = false;
    _auto_control.reset(now);
    if (_tilt.load() && !_benchmark.load()) {
        portENTER_CRITICAL(&_request_lock);
        _selected = anchor == UINT32_MAX ? _motion_presented_view.load() : anchor;
        _prefetch_direction.store(_auto_direction > 0 ? -1 : 1);
        // The first re-request is the displayed anchor, not a reversal from
        // an old unpresented target. Preserve the explicitly selected direction.
        _previous_request = _selected;
        _auto_origin_view.store(_selected);
        _auto_origin_tick.store(now + CAR_AUTO_PREROLL_MS);
        _auto_next_due = now + CAR_AUTO_PREROLL_MS + CAR_AUTO_SAMPLE_MS;
        _auto_control.reset(now + CAR_AUTO_PREROLL_MS);
        _epoch.fetch_add(1);
        portEXIT_CRITICAL(&_request_lock);
        _auto_prepare_active.store(_auto_running);
    }
    if (_timer && !_benchmark.load())
        lv_timer_set_period(_timer, _tilt.load() ? CAR_AUTO_GUI_MS : 16);
}
void CarDisplay::clearAutoReady()
{
    Pending *retired[3] = {};
    portENTER_CRITICAL(&_pending_lock);
    for (auto &item : retired) item = _auto_ready.pop().value;
    portEXIT_CRITICAL(&_pending_lock);
    for (auto *item : retired) freePending(item);
}
void CarDisplay::publishFrame(Frame *frame, bool auto_prepared, uint32_t due)
{
    // Auto repeatedly follows a moving target. Avoid redoing comparison and
    // publication for a view already displayed or waiting for the GUI.
    // A forced redraw invalidates _presented_epoch (or advances _epoch), so
    // screen recovery can still publish the same index again.
    const bool auto_live = _tilt.load() && !_benchmark.load() && frame->error == ESP_OK;
    if (auto_live && _presented_epoch.load() == frame->epoch &&
        _motion_presented_view.load() == frame->index) {
        car_perf_work(2); freeFrame(frame); return;
    }
    if (auto_live) {
        portENTER_CRITICAL(&_pending_lock);
        const Pending *queued = _pending.load();
        const bool duplicate = queued && queued->frame && queued->frame->error == ESP_OK &&
            queued->frame->epoch == frame->epoch && queued->frame->index == frame->index;
        portEXIT_CRITICAL(&_pending_lock);
        if (duplicate) { car_perf_work(2); freeFrame(frame); return; }
    }
    auto *pending = new (std::nothrow) Pending();
    if (!pending) { freeFrame(frame); return; }
    pending->frame = frame;
    if (auto_prepared) {
        // Prepare the delta against the immediately preceding future frame.
        // GUI verifies the pointer again; skipped predecessors safely full-flush.
        portENTER_CRITICAL(&_pending_lock);
        Pending *tail = _auto_ready.back();
        if (tail && tail->frame && tail->frame->epoch == frame->epoch) {
            pending->base = tail->frame;
            pending->base->references.fetch_add(1);
        }
        portEXIT_CRITICAL(&_pending_lock);
    }
    if (!pending->base) {
        portENTER_CRITICAL(&_comparison_lock);
        pending->base = _comparison_frame;
        if (pending->base) pending->base->references.fetch_add(1);
        portEXIT_CRITICAL(&_comparison_lock);
    }
    auto *base = pending->base;
    if (base && frame->error == ESP_OK && base->epoch == frame->epoch &&
        base->image.header.w == frame->image.header.w && base->image.header.h == frame->image.header.h) {
        pending->banded = (_tilt.load() && _motion_rate_milli.load()) || _benchmark.load() == 0;
        bool found=false;
        for(const auto &memo : _dirty_memo) if(memo.epoch==frame->epoch && memo.from==base->index && memo.to==frame->index) {
            pending->plan=memo.plan; found=true; break;
        }
        if(!found) {
            if (pending->banded) {
                pending->plan = car_dirty_plan(reinterpret_cast<uint16_t *>(base->pixels),
                    reinterpret_cast<uint16_t *>(frame->pixels), frame->image.header.w, frame->image.header.h);
            } else {
                pending->plan.bounds = car_dirty_region(reinterpret_cast<uint16_t *>(base->pixels),
                    reinterpret_cast<uint16_t *>(frame->pixels), frame->image.header.w, frame->image.header.h);
            }
            auto &memo=_dirty_memo[_dirty_memo_next++ % 16];
            memo={frame->epoch,base->index,frame->index,pending->plan};
        }
        pending->dirty = pending->plan.bounds;
    }
    // GUI owns pending immediately after exchange; retain trace metadata before
    // transferring ownership, never dereference frame after publication.
    const bool trace = (_tilt.load() || _touch_trace.load()) && frame->error == ESP_OK;
    const uint32_t trace_index = frame->index, trace_epoch = frame->epoch;
    if (auto_prepared) {
        portENTER_CRITICAL(&_pending_lock);
        const bool accepted = _auto_prepare_active.load() && _tilt.load() && !_benchmark.load() &&
            frame->epoch == _epoch.load() && _auto_ready.push(pending, due);
        portEXIT_CRITICAL(&_pending_lock);
        if (accepted) {
            car_perf_auto(0);
            car_motion_trace_record(CAR_TRACE_AUTO_PLAN, trace_index, trace_epoch, due);
        } else freePending(pending);
        return;
    }
    portENTER_CRITICAL(&_pending_lock);
    Pending *queued = _pending.load();
    const bool retain_progress = auto_live && queued && queued->frame &&
        queued->frame->error == ESP_OK && queued->frame->epoch == frame->epoch &&
        frame->epoch == _epoch.load() &&
        car_touch_keep_pending(_motion_presented_view.load(), queued->frame->index,
            frame->index, _latest_requested.load(), _count.load(), _prefetch_direction.load());
    if (retain_progress) {
        portEXIT_CRITICAL(&_pending_lock);
        car_perf_work(1);
        freePending(pending);
        return;
    }
    Pending *replaced = _pending.exchange(pending);
    portEXIT_CRITICAL(&_pending_lock);
    if (trace) {
        car_motion_trace_record(CAR_TRACE_PUBLISH, trace_index, trace_epoch, 0);
        if (replaced && replaced->frame)
            car_motion_trace_record(CAR_TRACE_REPLACED, replaced->frame->index,
                replaced->frame->epoch, trace_index);
    }
    if (replaced) car_perf_work(3);
    freePending(replaced);
}
void CarDisplay::workerTask(void *context)
{
    auto *app = static_cast<CarDisplay *>(context);
    app->workerLoop();
    app->_stopped.store(true, std::memory_order_release);
    vTaskDelete(nullptr);
}

void CarDisplay::motionTask(void *context)
{
    auto *app = static_cast<CarDisplay *>(context);
    app->motionLoop();
    app->_motion_stopped.store(true);
    vTaskDelete(nullptr);
}
void CarDisplay::motionLoop()
{
    qmi8658_dev_t imu = {};
    bool active = false;
    uint32_t session = UINT32_MAX, samples = 0;
    float neutral = 0, bias = 0;
    CarMotionControl motion;
    CarMotionFilter filter;
    int previous_direction = 0;
    int64_t previous = esp_timer_get_time(), report = previous;
    TickType_t sample_anchor = xTaskGetTickCount();
    const TickType_t sample_period = std::max<TickType_t>(1, pdMS_TO_TICKS(16));
    uint64_t sample_total_us = 0;
    uint32_t sample_intervals = 0, sample_max_us = 0;
    while (!_stop.load()) {
        sample_anchor = car_motion_sample_anchor(xTaskGetTickCount(), sample_anchor, sample_period);
        xTaskDelayUntil(&sample_anchor, sample_period);
        if (_benchmark.load() >= 8) continue; // USB supplies repeatable Motion demand, without IMU input.
        if (!_tilt.load() || _paused.load() || screen_power_is_off() || screen_power_menu_is_open() || _controls_visible.load()) {
            portENTER_CRITICAL(&_request_lock);
            if (!_benchmark.load()) _motion_rate_milli.store(0);
            portEXIT_CRITICAL(&_request_lock);
            if (active) {
                car_motion_trace_record(CAR_TRACE_TARGET, _tilt_request.load(), _epoch.load(), 0);
                qmi8658_enable_sensors(&imu, QMI8658_DISABLE_ALL); active = false;
            }
            continue;
        }
        const uint32_t sample_session = _tilt_session.load(), sample_epoch = _epoch.load();
        esp_err_t result = ESP_OK;
        if (!imu.dev_handle) {
            auto bus = bsp_i2c_get_handle();
            uint8_t address = 0;
            if (bus) for (uint8_t candidate : {QMI8658_ADDRESS_HIGH, QMI8658_ADDRESS_LOW}) {
                if (i2c_master_probe(bus, candidate, 100) == ESP_OK) { address = candidate; break; }
            }
            result = address ? qmi8658_init(&imu, bus, address) : ESP_ERR_NOT_FOUND;
            if (result == ESP_OK) result = qmi8658_enable_sensors(&imu, QMI8658_DISABLE_ALL);
            if (result == ESP_OK) result = qmi8658_set_accel_range(&imu, QMI8658_ACCEL_RANGE_8G);
            if (result == ESP_OK) result = qmi8658_set_accel_odr(&imu, QMI8658_ACCEL_ODR_62_5HZ);
            if (result == ESP_OK) result = qmi8658_set_gyro_range(&imu, QMI8658_GYRO_RANGE_512DPS);
            if (result == ESP_OK) result = qmi8658_set_gyro_odr(&imu, QMI8658_GYRO_ODR_62_5HZ);
            qmi8658_set_accel_unit_mps2(&imu, true);
            qmi8658_set_gyro_unit_dps(&imu, true);
            if (result == ESP_OK) ESP_LOGI(TAG, "QMI8658 ready at 0x%02x; accel + gyro 62.5 Hz", address);
        }
        if (result == ESP_OK && !active) {
            result = qmi8658_enable_sensors(&imu, QMI8658_ENABLE_ACCEL | QMI8658_ENABLE_GYRO);
            if (result == ESP_OK) {
                active = true; session = UINT32_MAX;
                _tilt_anchor.store(_tilt_request.load());
            }
        }
        float ax = 0, ay = 0, az = 0, gx = 0, gy = 0, gz = 0;
        if (result == ESP_OK) result = qmi8658_read_accel(&imu, &ax, &ay, &az);
        if (result == ESP_OK) result = qmi8658_read_gyro(&imu, &gx, &gy, &gz);
        if (result != ESP_OK) {
            portENTER_CRITICAL(&_request_lock);
            if (_tilt.load() && !_stop.load() && !_benchmark.load() &&
                sample_session == _tilt_session.load() && sample_epoch == _epoch.load()) {
                _motion_error.store(result); _motion_rate_milli.store(0); _tilt.store(false);
            }
            portEXIT_CRITICAL(&_request_lock);
            if (imu.dev_handle) {
                qmi8658_enable_sensors(&imu, QMI8658_DISABLE_ALL);
                i2c_master_bus_rm_device(imu.dev_handle);
                imu = {}; active = false;
            }
            continue;
        }
        float angle = std::atan2(-ax, std::sqrt(ay * ay + az * az)) * 57.2957795f;
        int64_t now = esp_timer_get_time();
        if (!_tilt.load() || _benchmark.load() || sample_session != _tilt_session.load() || sample_epoch != _epoch.load()) {
            previous = now; continue;
        }
        if (session != sample_session) {
            session = sample_session; samples = 0; neutral = bias = 0;
            sample_total_us = sample_intervals = sample_max_us = 0;
        }
        if (samples < 16) {
            requestMotionFrame(_tilt_request.load(), 0, sample_session, sample_epoch);
            neutral += angle; bias += gy; ++samples; previous = now;
            if (samples == 16) {
                neutral /= 16; bias /= 16; filter.reset(neutral);
                motion.reset(_tilt_anchor.load(), _count.load());
                previous_direction = 0;
                ESP_LOGI(TAG, "Motion fast calibrated: neutral %.2f deg, gyro bias %.2f dps; correction 25 ms, immediate reversal/neutral", neutral, bias);
            }
            continue;
        }
        const uint32_t interval_us = static_cast<uint32_t>(now - previous);
        car_motion_trace_record(CAR_TRACE_SAMPLE, _tilt_request.load(), sample_epoch, interval_us);
        sample_total_us += interval_us; ++sample_intervals;
        sample_max_us = std::max(sample_max_us, interval_us);
        float dt = std::min(interval_us / 1000000.0f, 0.1f);
        previous = now;
        const float relative = filter.update(angle, gy - bias, dt);
        const double effective_rate = motion.speed(relative);
        const int direction = effective_rate > 0 ? 1 : effective_rate < 0 ? -1 : 0;
        if (direction != previous_direction) {
            // Reversal/neutral starts at what the user can actually see, not at
            // an ahead-of-display target that first has to be unwound.
            motion.reset(_motion_presented_view.load(), _count.load());
            previous_direction = direction;
        }
        requestMotionFrame(motion.advance(relative, dt), static_cast<int32_t>(effective_rate * 1000),
                           sample_session, sample_epoch);
        if (now - report > 2000000) {
            ESP_LOGD(TAG, "Motion angle %.2f deg; request_rate %.2f views/s; speed_scale=2/3; frame %lu; sample_avg_ms=%.2f sample_max_ms=%.2f direct=1", relative,
                     effective_rate, static_cast<unsigned long>(_tilt_request.load()),
                     sample_intervals ? sample_total_us / (1000.0 * sample_intervals) : 0, sample_max_us / 1000.0);
            sample_total_us = sample_intervals = sample_max_us = 0;
            report = now;
        }
    }
    if (imu.dev_handle) {
        qmi8658_enable_sensors(&imu, QMI8658_DISABLE_ALL);
        i2c_master_bus_rm_device(imu.dev_handle);
    }
}
void CarDisplay::workerLoop()
{
    CarPack pack;
    esp_err_t result = pack.openPreferred(_stop);
    _using_qoi.store(pack.qoi()); _qoi_available.store(pack.qoi());
    uint8_t *input = nullptr;
    if (result == ESP_OK) {
        input = static_cast<uint8_t *>(heap_caps_malloc(FRAME_INPUT_CAPACITY, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
        if (!input) result = ESP_ERR_NO_MEM;
    }
    if (result != ESP_OK) {
        auto *frame = new (std::nothrow) Frame();
        if (frame) {
            frame->error = result; frame->epoch = _epoch.load();
            publishFrame(frame);
        }
        return;
    }
    _count.store(pack.count());
    ESP_LOGI(TAG, "Material ready: %lu frames, %lux%lu", static_cast<unsigned long>(pack.count()),
             static_cast<unsigned long>(pack.width()), static_cast<unsigned long>(pack.height()));
    CarFrameCache<Frame *, 8> cache;
    uint32_t cache_epoch = UINT32_MAX, blocked_prefetch = UINT32_MAX;
    auto clear_cache = [&]() { while (Frame *cached = cache.pop()) freeFrame(cached); };
    jpeg_dec_handle_t decoder = nullptr;
    jpeg_dec_config_t config = DEFAULT_JPEG_DEC_CONFIG();
    config.output_type = JPEG_PIXEL_FORMAT_RGB565_LE;
    if (jpeg_dec_open(&config, &decoder) != JPEG_ERR_OK) {
        heap_caps_free(input); return;
    }
    auto reader = std::make_unique<CarReadPipeline>(pack, input, FRAME_INPUT_CAPACITY);
    ESP_LOGI(TAG, "SD/decode overlap: %s; two bounded input slots", reader->start() ? "enabled" : "serial fallback");
    ESP_LOGI(TAG, "Auto supply: forward complete-frame buffer=3; sample=40ms preroll=80ms; 13.5s target; trace=128");
    unsigned storage_mode = 0;
    unsigned storage_codec = 0;
    bool qoi_failed = false;
    int64_t stats_started = esp_timer_get_time(), read_us = 0, decode_us = 0;
    uint32_t decoded = 0;
    uint32_t auto_epoch = UINT32_MAX;
    uint64_t auto_offset = CAR_AUTO_SAMPLE_MS;
    bool was_auto = false;
    while (!_stop.load()) {
        const uint32_t epoch = _epoch.load();
        const unsigned mode = _benchmark.load();
        const bool cache_enabled = mode == 0 || mode == 4 || mode >= 8;
        if (_codec_requested.exchange(false)) {
            clear_cache(); reader.reset(); pack.close(); _codec_running.store(true);
            auto cancel = [](void *context) {
                auto *app = static_cast<CarDisplay *>(context);
                return app->_stop.load() || app->_paused.load() || app->_codec_cancel.load() ||
                    screen_power_is_off() || screen_power_menu_is_open() || app->_controls_visible.load();
            };
            if(_codec_verify.load()) car_qoi_verify(cancel,this);
            else if(_codec_prepare.load()) car_qoi_prepare(cancel,this);
            else car_codec_bench(cancel,this);
            _codec_running.store(false);
            if(pack.openPreferred(_stop)!=ESP_OK) break;
            _using_qoi.store(pack.qoi()); _qoi_available.store(pack.qoi());
            _epoch.fetch_add(1); _requested.store(_latest_requested.load());
            reader = std::make_unique<CarReadPipeline>(pack, input, FRAME_INPUT_CAPACITY); reader->start();
            storage_mode = 0;
            storage_codec = UINT32_MAX; // Reapply Auto's diagnostic format after CODEC reopens.
            continue;
        }
        const unsigned desired_codec = mode == 0 && _tilt.load() ? _auto_codec.load() : 0;
        if (storage_mode != mode || storage_codec != desired_codec || _auto_codec_busy.load()) {
            reader.reset(); clear_cache();
            clearAutoReady();
            result = mode == 2 || mode == 3 || desired_codec == 1 || (qoi_failed && desired_codec != 2) ?
                pack.open(_stop) : pack.openPreferred(_stop);
            const unsigned current_codec = !_benchmark.load() && _tilt.load() ? _auto_codec.load() : 0;
            if (_stop.load()) break;
            if (epoch != _epoch.load() || mode != _benchmark.load() || desired_codec != current_codec) {
                storage_codec = UINT32_MAX; continue; // A cancelled open cannot terminate Touch's worker.
            }
            if (result == ESP_OK && desired_codec == 2 && !pack.qoi()) result = ESP_ERR_NOT_FOUND;
            if (result != ESP_OK) {
                _auto_prepare_active.store(false); _auto_compare_pending.store(false); _auto_codec_busy.store(false);
                _auto_diag_status.store(3);
                auto *error = new (std::nothrow) Frame();
                if (error) { error->error = result; error->epoch = epoch; publishFrame(error); }
                if (!_tilt.load()) break; // Genuine normal Touch storage failure retains its original exit policy.
                while (!_stop.load() && epoch == _epoch.load() && _tilt.load() && mode == _benchmark.load())
                    xSemaphoreTake(_signal, pdMS_TO_TICKS(8));
                storage_codec = UINT32_MAX; continue;
            }
            _using_qoi.store(pack.qoi());
            _epoch.fetch_add(1); _requested.store(_latest_requested.load());
            reader = std::make_unique<CarReadPipeline>(pack,input,FRAME_INPUT_CAPACITY);reader->start();
            storage_mode = mode;
            storage_codec = desired_codec;
            _auto_codec_busy.store(false);
            continue;
        }
        if (_auto_compare_pending.load()) { xSemaphoreTake(_signal, pdMS_TO_TICKS(8)); continue; }
        if (cache_epoch != epoch) {
            clear_cache(); cache_epoch = epoch; blocked_prefetch = UINT32_MAX;
            // Storage-mode transitions also advance epoch after the GUI starts
            // a diagnostic. Bind timing to the epoch that owns actual frames.
            if (_tilt.load()) car_motion_trace_begin(epoch);
        }
        if (_paused.load() || screen_power_is_off() || screen_power_menu_is_open() || _controls_visible.load() || _benchmark.load() == 1) {
            xSemaphoreTake(_signal, pdMS_TO_TICKS(100));
            continue;
        }
        const bool auto_supply = mode == 0 && _tilt.load() && _auto_prepare_active.load();
        if (auto_supply != was_auto) {
            clear_cache(); // Auto spends its frame budget on future views, not history.
            if (!auto_supply) clearAutoReady(); // Includes asynchronous material-error exit.
            was_auto = auto_supply;
        }
        uint32_t auto_origin = 0, auto_anchor = 0;
        int auto_direction = 0;
        uint32_t auto_due = 0;
        if (auto_supply) {
            portENTER_CRITICAL(&_pending_lock);
            const bool full = _auto_ready.full();
            const size_t depth = _auto_ready.size();
            portEXIT_CRITICAL(&_pending_lock);
            if (full) { xSemaphoreTake(_signal, pdMS_TO_TICKS(8)); continue; }
            if (depth && !car_prefetch_admit(heap_caps_get_free_size(MALLOC_CAP_SPIRAM),
                                           pack.width() * pack.height() * 2)) {
                xSemaphoreTake(_signal, pdMS_TO_TICKS(8)); continue;
            }
            portENTER_CRITICAL(&_request_lock);
            auto_origin = _auto_origin_tick.load(); auto_anchor = _auto_origin_view.load();
            auto_direction = _prefetch_direction.load();
            const bool same_epoch = epoch == _epoch.load();
            portEXIT_CRITICAL(&_request_lock);
            if (!same_epoch) continue;
            if (auto_epoch != epoch) { auto_epoch = epoch; auto_offset = CAR_AUTO_SAMPLE_MS; }
            const uint32_t now = lv_tick_get();
            // Skip only work not started. Never build a growing queue of late
            // requests or increase the fixed sampling interval under load.
            const uint32_t planned = car_auto_view(auto_anchor, auto_offset, pack.count(), auto_direction);
            const bool started_input = reader->hasInput(planned, epoch);
            const bool useful_input = car_touch_read_state(_motion_presented_view.load(), planned,
                _latest_requested.load(), pack.count(), auto_direction) == 1;
            // A pre-offered read is already real work. Reuse useful progress,
            // then stop offering late future work so the next unstarted plan
            // can catch up without accumulating an ever-growing latency.
            const auto choice = car_auto_choose_input(now, auto_origin, auto_offset, started_input, useful_input);
            if (choice.reused || choice.skipped) car_perf_auto_plan(choice.skipped, choice.reused, choice.discarded);
            auto_offset = choice.offset;
            auto_due = auto_origin + static_cast<uint32_t>(auto_offset);
        }
        uint32_t index = auto_supply ? car_auto_view(auto_anchor, auto_offset, pack.count(), auto_direction) :
                                      _requested.exchange(UINT32_MAX);
        bool prefetch = false;
        const uint32_t target = _latest_requested.load();
        const int direction = _prefetch_direction.load();
        // Normal Touch and Auto differ only in their target producer.
        // USB Motion pressure diagnostics retain their existing path.
        const bool moving_motion = _tilt.load() && _motion_rate_milli.load() && mode >= 8;
        const bool touch_mode = mode == 0 && !auto_supply;
        if ((touch_mode || moving_motion) && index < pack.count()) index = target;
        if (!auto_supply && index >= pack.count() && cache_enabled && !moving_motion &&
            target != blocked_prefetch && cache.peek(target)) {
            // Same bounded neighborhood and demand priority for Touch and Auto.
            for (int step : {1, 2, -1}) {
                const uint32_t candidate = car_neighbor(target, direction * step, pack.count());
                if (mode == 4 && (candidate + pack.count() - _bench_cache_base.load()) % pack.count() >= 8) continue;
                if (!cache.peek(candidate)) { index = candidate; prefetch = true; break; }
            }
        }
        if (index >= pack.count()) {
            xSemaphoreTake(_signal, pdMS_TO_TICKS(100));
            continue;
        }
        auto motion_frame_allowed = [&](uint32_t candidate) {
            return _tilt.load() && epoch == _epoch.load() &&
                car_motion_read_state(_motion_presented_view.load(), candidate, _latest_requested.load(),
                    pack.count(), _motion_rate_milli.load()) == 1;
        };
        auto follow_motion_target = [&]() {
            const uint32_t latest = _latest_requested.load();
            if (moving_motion && motion_frame_allowed(latest)) {
                uint32_t empty = UINT32_MAX;
                _requested.compare_exchange_strong(empty, latest);
            }
        };
        if (!auto_supply && cache_enabled && !prefetch) {
            Frame *cached = cache.find(index);
            if (cached) {
                if (moving_motion && !motion_frame_allowed(cached->index)) {
                    car_perf_motion_drop(CAR_MOTION_AFTER_DECODE);
                    follow_motion_target(); continue;
                }
                car_perf_cache(true);
                cached->references.fetch_add(1); // pending owns a distinct reference
                publishFrame(cached);
                // A cache hit bypasses the normal decode-tail handoff. Auto
                // still needs to converge if its target changed during lookup.
                if (mode == 0 && _tilt.load()) {
                    const uint32_t latest = _latest_requested.load();
                    if (index != latest) {
                        uint32_t empty = UINT32_MAX;
                        _requested.compare_exchange_strong(empty, latest);
                    }
                }
                if (moving_motion && cached->index != _latest_requested.load()) follow_motion_target();
                continue;
            }
            car_perf_cache(false);
        }
        if (prefetch && !car_prefetch_admit(heap_caps_get_free_size(MALLOC_CAP_SPIRAM),
                                          pack.width() * pack.height() * 2)) {
            xSemaphoreTake(_signal, pdMS_TO_TICKS(100)); continue;
        }
        Frame *frame = nullptr;
        if (xQueueReceive(_recycled, &frame, 0) != pdTRUE) frame = new (std::nothrow) Frame();
        if (!frame) { xSemaphoreTake(_signal, pdMS_TO_TICKS(100)); continue; }
        frame->references.store(1);
        frame->owner = this;
        frame->error = ESP_OK;
        frame->epoch = epoch;
        frame->index = index;
        int64_t started = esp_timer_get_time();
        size_t input_bytes = 0;
        const bool touch_demand = touch_mode && !prefetch;
        auto *slot = moving_motion ? reader->takeMotionLatest(epoch, pack.count(),
            _motion_presented_view, _latest_requested, _prefetch_direction, _motion_rate_milli, _epoch, _stop) :
            touch_demand ? reader->takeTouch(epoch, pack.count(), _motion_presented_view,
            _latest_requested, _prefetch_direction, _epoch, _stop) :
            reader->take(index, epoch, _stop, &_epoch, nullptr, 0,
                         prefetch ? &_requested : nullptr);
        if (!slot) {
            freeFrame(frame); if (_stop.load()) break;
            follow_motion_target(); continue;
        }
        index = slot->index; frame->index = index;
        if (touch_demand || (moving_motion && !prefetch)) {
            // The reader may have followed a newer request while reading. Clear
            // only that consumed request, never a different/newer target.
            uint32_t consumed = index;
            _requested.compare_exchange_strong(consumed, UINT32_MAX);
        }
        auto follow_touch_target = [&]() {
            const uint32_t latest = _latest_requested.load();
            if (touch_demand && index != latest) {
                uint32_t empty = UINT32_MAX;
                _requested.compare_exchange_strong(empty, latest);
            }
        };
        auto touch_frame_allowed = [&]() {
            return car_touch_read_state(_motion_presented_view.load(), index, _latest_requested.load(),
                pack.count(), _prefetch_direction.load()) == 1;
        };
        frame->error = slot->error;
        input_bytes = slot->length;
        read_us += slot->elapsed;
        if (_stop.load() || _paused.load() || epoch != _epoch.load() ||
            screen_power_is_off() || screen_power_menu_is_open() || _controls_visible.load()) {
            reader->release(slot); freeFrame(frame); continue;
        }
        if (moving_motion && !prefetch && !motion_frame_allowed(index)) {
            car_perf_motion_drop(CAR_MOTION_BEFORE_DECODE);
            car_motion_trace_record(CAR_TRACE_DROP, index, epoch, CAR_MOTION_BEFORE_DECODE);
            follow_motion_target(); reader->release(slot); freeFrame(frame); continue;
        }
        if (touch_demand && !touch_frame_allowed()) {
            car_perf_work(0);
            follow_touch_target(); reader->release(slot); freeFrame(frame); continue;
        }
        if (prefetch && (_stop.load() || _paused.load() || epoch != _epoch.load() ||
            screen_power_is_off() || screen_power_menu_is_open() || _controls_visible.load() ||
            (_latest_requested.load() != target && _latest_requested.load() != index) ||
            _prefetch_direction.load() != direction)) {
            car_perf_prefetch(true); reader->release(slot); freeFrame(frame); continue;
        }
        // Overlap the next useful input with decode for both Touch and Auto.
        uint32_t ahead = car_neighbor(index, mode == 3 || mode == 7 ? -1 : direction, pack.count());
        if (auto_supply) {
            ahead = car_auto_view(auto_anchor, auto_offset + CAR_AUTO_SAMPLE_MS, pack.count(), auto_direction);
        } else if (moving_motion) {
            ahead = _latest_requested.load();
        } else if (touch_demand) {
            const uint32_t latest = _latest_requested.load();
            ahead = latest != index ? latest : car_neighbor(index, _prefetch_direction.load(), pack.count());
        }
        const bool offer_on_time = !auto_supply || car_auto_offer_next(lv_tick_get(), auto_due);
        if (offer_on_time && mode != 4 && ahead != index && (!cache_enabled || !cache.peek(ahead))) {
            if (touch_demand) reader->offerTouch(ahead, epoch);
            else if (moving_motion) {
                if (motion_frame_allowed(ahead)) reader->offerTouch(ahead, epoch);
            }
            else reader->offer(ahead, epoch);
        }
        started = esp_timer_get_time();
        jpeg_dec_io_t io = {};
        io.inbuf = slot->data; io.inbuf_len = static_cast<int>(input_bytes);
        jpeg_dec_header_info_t info = {};
        int output_bytes = 0;
        if (pack.qoi()) {
            info.width = pack.width(); info.height = pack.height(); output_bytes = pack.width()*pack.height()*2;
        } else if (frame->error == ESP_OK && (jpeg_dec_parse_header(decoder, &io, &info) != JPEG_ERR_OK ||
            jpeg_dec_get_outbuf_len(decoder, &output_bytes) != JPEG_ERR_OK || output_bytes <= 0 ||
            static_cast<size_t>(output_bytes) > PIXEL_CAPACITY ||
            info.width != pack.width() || info.height != pack.height())) frame->error = ESP_ERR_INVALID_SIZE;
        if (frame->error == ESP_OK) {
            if (frame->capacity < static_cast<size_t>(output_bytes)) {
                heap_caps_free(frame->pixels);
                frame->pixels = static_cast<uint8_t *>(heap_caps_aligned_alloc(
                    16, output_bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
                frame->capacity = frame->pixels ? output_bytes : 0;
            }
            if (!frame->pixels) frame->error = ESP_ERR_NO_MEM;
        }
        if (frame->error == ESP_OK) {
            io.outbuf = frame->pixels;
            if (pack.qoi()) {
                const bool ok = car_qoi565(slot->data, input_bytes,
                    reinterpret_cast<uint16_t *>(frame->pixels), info.width, info.height);
                if (!ok) frame->error = ESP_FAIL;
            } else if (jpeg_dec_process(decoder, &io) != JPEG_ERR_OK) frame->error = ESP_FAIL;
            frame->image.header.magic = LV_IMAGE_HEADER_MAGIC;
            frame->image.header.cf = LV_COLOR_FORMAT_RGB565;
            frame->image.header.w = info.width; frame->image.header.h = info.height;
            frame->image.header.stride = info.width * 2;
            frame->image.data_size = output_bytes;
            frame->image.data = frame->pixels;
        }
        const uint32_t decode_elapsed = static_cast<uint32_t>(esp_timer_get_time() - started);
        car_perf_jpeg(decode_elapsed, frame->error == ESP_OK);
        if ((_tilt.load() && mode == 0) || moving_motion || (_touch_trace.load() && mode == 0))
            car_motion_trace_record(CAR_TRACE_DECODE, index, epoch, decode_elapsed);
        reader->release(slot);
        if(frame->error != ESP_OK && pack.qoi() && cache_enabled) {
            if (desired_codec == 2) {
                if (epoch != _epoch.load() || !_tilt.load()) { freeFrame(frame); continue; }
                publishFrame(frame); _auto_prepare_active.store(false); _auto_diag_status.store(3);
                while (!_stop.load() && epoch == _epoch.load() && _tilt.load())
                    xSemaphoreTake(_signal, pdMS_TO_TICKS(8));
                storage_codec = UINT32_MAX; continue;
            }
            ESP_LOGW(TAG,"QOI companion failed; returning to original JPEG");
            reader.reset(); clear_cache(); freeFrame(frame); qoi_failed=true; _qoi_available.store(false);
            if(pack.open(_stop)!=ESP_OK) break;
            _using_qoi.store(false); _epoch.fetch_add(1); _requested.store(_latest_requested.load());
            reader=std::make_unique<CarReadPipeline>(pack,input,FRAME_INPUT_CAPACITY);reader->start();
            continue;
        }
        decode_us += esp_timer_get_time() - started;
        ++decoded;
        int64_t stats_now = esp_timer_get_time();
        if (stats_now - stats_started >= 5000000) {
            ESP_LOGD(TAG, "Decode stats: %lu frames/%.2fs; SD %.2fms, JPEG %.2fms per frame",
                     static_cast<unsigned long>(decoded), (stats_now - stats_started) / 1000000.0,
                     read_us / (1000.0 * decoded), decode_us / (1000.0 * decoded));
            stats_started = stats_now; read_us = decode_us = 0; decoded = 0;
        }
        if (_stop.load() || _paused.load() || epoch != _epoch.load() || screen_power_is_off() ||
            screen_power_menu_is_open() || _controls_visible.load()) {
            freeFrame(frame); continue;
        }
        if (prefetch) {
            if (frame->error != ESP_OK) {
                blocked_prefetch = target; freeFrame(frame); continue;
            }
            car_perf_prefetch(false);
        }
        if (!auto_supply && cache_enabled && frame->error == ESP_OK && car_cache_admit(heap_caps_get_free_size(MALLOC_CAP_SPIRAM))) {
            frame->references.fetch_add(1); // cache's reference
            freeFrame(cache.insert(index, frame));
        }
        if (touch_demand && frame->error == ESP_OK && !touch_frame_allowed()) {
            car_perf_work(1);
            follow_touch_target(); freeFrame(frame); continue;
        }
        if (prefetch) {
            uint32_t waiting = index;
            if (_requested.compare_exchange_strong(waiting, UINT32_MAX)) {
                car_perf_cache(false); // demand arrived during speculative decode
            } else { freeFrame(frame); continue; }
        }
        // Keep demand progress even during continuous movement. If the latest
        // target is already cached, prefer that view over an obsolete decode.
        if (!auto_supply && cache_enabled && _latest_requested.load() != index) {
            if (Frame *latest = cache.find(_latest_requested.load())) {
                latest->references.fetch_add(1); freeFrame(frame); frame = latest;
            }
        }
        if (moving_motion && frame->error == ESP_OK && !motion_frame_allowed(frame->index)) {
            car_perf_motion_drop(CAR_MOTION_AFTER_DECODE);
            car_motion_trace_record(CAR_TRACE_DROP, frame->index, epoch, CAR_MOTION_AFTER_DECODE);
            follow_motion_target(); freeFrame(frame); vTaskDelay(1); continue;
        }
        const bool follow_motion = moving_motion && frame->index != _latest_requested.load();
        if (auto_supply) {
            const bool ok = frame->error == ESP_OK;
            publishFrame(frame, ok, auto_due);
            auto_offset += CAR_AUTO_SAMPLE_MS;
        } else publishFrame(frame);
        follow_touch_target();
        if (follow_motion) follow_motion_target();
        // A fully overlapped read can leave this core permanently runnable.
        // Preserve one tick for IDLE1 rather than disabling its watchdog.
        vTaskDelay(1);
    }
    clear_cache();
    reader.reset();
    jpeg_dec_close(decoder);
    heap_caps_free(input);
}
void CarDisplay::requestFrame(uint32_t index)
{
    portENTER_CRITICAL(&_request_lock);
    queueFrameLocked(index);
    portEXIT_CRITICAL(&_request_lock);
    if ((_touch_trace.load() || _tilt.load()) && !_benchmark.load()) {
        // Shared Touch/Auto trace encodes direction; derive speed from timestamps.
        const int32_t direction = _prefetch_direction.load() < 0 ? 1 : -1;
        car_motion_trace_record(CAR_TRACE_TARGET, index, _epoch.load(), static_cast<uint32_t>(direction));
    }
    if (_signal) xSemaphoreGive(_signal);
}
void CarDisplay::queueFrameLocked(uint32_t index)
{
    if (_codec_running.load()) _codec_cancel.store(true);
    const uint32_t count = _count.load();
    _prefetch_direction.store(car_request_direction(_previous_request, index, count, _prefetch_direction.load()));
    _previous_request = index;
    _latest_requested.store(index);
    _requested.store(index);
}
void CarDisplay::requestMotionFrame(uint32_t index, int32_t rate, uint32_t session, uint32_t epoch)
{
    bool changed = false;
    portENTER_CRITICAL(&_request_lock);
    // A sensor read may finish after Touch/close/benchmark or a new calibration
    // session has started. Only the still-active Motion session may submit it.
    if (_tilt.load() && !_stop.load() && !_paused.load() && !_controls_visible.load() &&
        !_benchmark.load() && session == _tilt_session.load() && epoch == _epoch.load()) {
        const int32_t old_rate = _motion_rate_milli.load();
        const auto direction = [](int32_t value) { return value > 0 ? 1 : value < 0 ? -1 : 0; };
        changed = index != _latest_requested.load() || direction(rate) != direction(old_rate);
        _tilt_request.store(index);
        _motion_rate_milli.store(rate);
        if (changed) {
            queueFrameLocked(index);
            if (rate) _prefetch_direction.store(rate > 0 ? -1 : 1);
        }
    }
    portEXIT_CRITICAL(&_request_lock);
    if (changed) car_motion_trace_record(CAR_TRACE_TARGET, index, epoch, static_cast<uint32_t>(rate));
    if (changed && _signal) xSemaphoreGive(_signal);
}
void CarDisplay::timerCallback(lv_timer_t *timer)
{
    static_cast<CarDisplay *>(lv_timer_get_user_data(timer))->tick();
}
void CarDisplay::tick()
{
    if (_auto_compare_pending.load() && !_auto_codec_busy.load() && !_paused.load() &&
        _tilt.load() && !screen_power_is_off() && !screen_power_menu_is_open() && !_controls_visible.load()) {
        resetAutoInput(_auto_compare_view);
        // Baseline is the actual GUI view. The requested anchor appears in
        // subsequent samples; the initial preroll is included in both formats.
        const bool started = car_auto_profile_begin(lv_tick_get(), _epoch.load(), _using_qoi.load(),
                                                    _motion_presented_view.load(), _auto_direction);
        _auto_diag_status.store(started ? 2 : 3);
        if (!started) { _auto_prepare_active.store(false); _auto_running = false; }
        _auto_compare_pending.store(false);
        if (_signal) xSemaphoreGive(_signal);
    }
    if (screen_power_is_off() || screen_power_menu_is_open() || _controls_visible.load()) {
        car_auto_profile_cancel(lv_tick_get());
        if (_auto_compare_pending.exchange(false)) _auto_diag_status.store(4);
        _inertia.cancel(); _dragging = false;
        if (!_ui_was_gated && _tilt.load()) {
            _auto_prepare_active.store(false); _epoch.fetch_add(1); clearAutoReady();
        }
        _ui_was_gated = true;
        _force_full = true;
        _presented_epoch.store(UINT32_MAX);
        _auto_control.reset(lv_tick_get());
        if (_benchmark.load()) endBenchmark();
        return;
    }
    // A demand decode may have been discarded while gated. On resume, submit
    // the current view again even if no new drag/motion sample has arrived.
    if (_ui_was_gated) { _ui_was_gated = false; resetAutoInput(); requestFrame(_selected); }
    const uint32_t now = lv_tick_get();
    portENTER_CRITICAL(&_pending_lock);
    const unsigned profile_depth = _auto_ready.size();
    portEXIT_CRITICAL(&_pending_lock);
    car_auto_profile_tick(now, _epoch.load(), _using_qoi.load(), _motion_presented_view.load(), profile_depth,
        _tilt.load() && _auto_running && !_benchmark.load() && !_auto_codec_busy.load());
    if (_tilt.load() && !_benchmark.load() && _auto_running && _auto_direction && _count.load()) {
        const uint32_t origin = _auto_origin_tick.load();
        const int32_t frames = car_auto_due(now, origin) ?
            _auto_control.advance(now, _count.load(), _auto_direction) : 0;
        if (frames) {
            _selected = car_frame_step(_selected, frames, _count.load());
            requestFrame(_selected);
        }
    } else _auto_control.reset(now);
    if (_benchmark.load() >= 8 && _count.load()) {
        const int rate = _benchmark.load() == 8 ? 40 : 80;
        _motion_rate_milli.store(rate * 1000);
        _tilt_request.store(car_neighbor(_bench_saved,
            -static_cast<int>((now - _bench_start) * rate / 1000), _count.load()));
    }
    if (!_dragging && !_tilt.load() && !_benchmark.load() && _count.load()) {
        const int32_t frames = _inertia.advance(now);
        if (frames) {
            _selected = car_frame_step(_selected, frames, _count.load());
            requestFrame(_selected);
        }
    }
    if (_benchmark.load()) {
        if (now - _bench_start >= 17000) { endBenchmark(true); return; }
        if (now - _bench_start >= 1000 && !_bench_report) {
            car_perf_measure_begin(&_perf_start);
            _perf_previous = _perf_start; _bench_report = now;
            _bench_measure_start = now;
            ESP_LOGI(TAG, "PERF BEGIN mode=%s warmup=1000ms measurement=16000ms",
                     benchmarkName(_benchmark.load()));
        }
        if (_bench_report && now - _bench_report >= 5000)
            reportPerformance(benchmarkName(_benchmark.load()));
        if (_benchmark.load() == 1) {
            _force_full = true;
            portENTER_CRITICAL(&_comparison_lock);
            _comparison_frame = nullptr;
            portEXIT_CRITICAL(&_comparison_lock);
            car_perf_stats_t stats; car_perf_snapshot(&stats);
            if (!_bench_presented || stats.frames > _bench_completed) {
                _bench_completed = stats.frames; _bench_presented = true; _front ^= 1;
                lv_obj_add_flag(_status, LV_OBJ_FLAG_HIDDEN);
                lv_image_set_src(_image[0], &_ram[_front]->image);
                lv_obj_center(_image[0]); lv_obj_invalidate(_image[0]);
            }
            return;
        }
    }
    portENTER_CRITICAL(&_pending_lock);
    Pending *pending = _pending.exchange(nullptr);
    Pending *skipped[3] = {};
    unsigned skipped_count = 0;
    uint32_t consumed_due = 0;
    bool consumed_auto = false;
    const bool buffered_auto = _tilt.load() && !_benchmark.load() && _auto_prepare_active.load();
    if (buffered_auto && !pending) {
        // A late GUI tick consumes the newest due view, never a burst of stale
        // frames. Future views remain queued and retain their original deadline.
        for (unsigned i = 0; i < 3; ++i) {
            const auto item = _auto_ready.popDue(now);
            if (!item.value) break;
            if (pending) skipped[skipped_count++] = pending;
            pending = item.value; consumed_due = item.due; consumed_auto = true;
        }
    }
    const bool auto_empty = _auto_ready.size() == 0;
    portEXIT_CRITICAL(&_pending_lock);
    for (unsigned i = 0; i < skipped_count; ++i) {
        car_perf_auto(2); freePending(skipped[i]);
    }
    if (consumed_auto) {
        car_perf_auto(1); _auto_next_due = consumed_due + CAR_AUTO_SAMPLE_MS;
        _auto_starved = false;
        if (_signal) xSemaphoreGive(_signal);
    } else if (buffered_auto && !pending && auto_empty && car_auto_due(now, _auto_next_due) && !_auto_starved) {
        _auto_starved = true; car_perf_auto(3);
    }
    Frame *frame = pending ? pending->frame : nullptr;
    if (pending) pending->frame = nullptr; // transfer its reference to GUI
    // The worker may finish the same view while GUI ownership is changing.
    // Keep this final guard in the GUI, where _force_full and _shown are owned.
    if (frame && frame->error == ESP_OK && _tilt.load() && !_benchmark.load() &&
        !_force_full && _shown[0] && _shown[0]->epoch == frame->epoch &&
        _shown[0]->index == frame->index) {
        car_perf_work(2);
        freeFrame(frame); frame = nullptr;
    }
    // Fixed-rate USB Motion diagnostics retain their signed-rate frame policy.
    if (frame && frame->error == ESP_OK && _tilt.load() && _benchmark.load() >= 8 && _shown[0] &&
        !car_motion_frame_allowed(_shown[0]->index, frame->index, _count.load(), _motion_rate_milli.load())) {
        freeFrame(frame); frame = nullptr;
    }
    if (frame && frame->error == ESP_OK && !_benchmark.load() && _shown[0] &&
        car_touch_read_state(_shown[0]->index, frame->index, _selected, _count.load(),
            _prefetch_direction.load()) != 1) {
        car_perf_work(4);
        freeFrame(frame); frame = nullptr;
        // The GUI may reverse after worker publication. Re-submit demand so a
        // rejected late frame cannot leave Touch/Auto idle before the final view.
        requestFrame(_selected);
    }
    if (frame) {
        if (frame->epoch != _epoch.load()) freeFrame(frame);
        else if (frame->error != ESP_OK) {
            ESP_LOGE(TAG, "Material/decode error: %s", esp_err_to_name(frame->error));
            lv_label_set_text_fmt(_status, "SD car material unavailable (%s)\n/cars/frames.carpack\nUse Home to return",
                                 esp_err_to_name(frame->error));
            lv_obj_remove_flag(_status, LV_OBJ_FLAG_HIDDEN);
            freeFrame(frame);
            _tilt.store(false); updateModeControls();
        } else {
            lv_obj_add_flag(_status, LV_OBJ_FLAG_HIDDEN);
            const uint8_t next = 0;
            // Drop LVGL's reference before releasing the old RGB buffer. No
            // worker ever touches LVGL objects or a displayed frame.
            const bool partial = !_force_full && pending->base == _shown[next] &&
                pending->base && pending->base->epoch == frame->epoch &&
                lv_image_get_src(_image[next]) == &_display_image &&
                _display_image.header.w == frame->image.header.w && _display_image.header.h == frame->image.header.h;
            car_perf_gui(partial);
            lv_image_cache_drop(&_display_image);
            _display_image = frame->image;
            // Publish the new weak baseline before releasing the previous owner.
            portENTER_CRITICAL(&_comparison_lock);
            _comparison_frame = frame;
            portEXIT_CRITICAL(&_comparison_lock);
            if (_shown[next]) lv_image_cache_drop(&_shown[next]->image);
            freeFrame(_shown[next]);
            _shown[next] = frame;
            _motion_presented_view.store(frame->index);
            _presented_epoch.store(frame->epoch);
            if (_tilt.load() || _touch_trace.load()) car_motion_trace_record(CAR_TRACE_GUI, frame->index, frame->epoch,
                !partial ? 0 : pending->dirty.empty() ? 3 : pending->banded ? 2 : 1);
            if (!partial) {
                lv_image_set_src(_image[next], &_display_image);
                lv_obj_center(_image[next]);
                lv_obj_invalidate(_image[next]);
            } else if (pending->banded) {
                lv_area_t origin;
                lv_obj_get_coords(_image[next], &origin);
                for (unsigned i = 0; i < pending->plan.count; ++i) {
                    const auto &r = pending->plan.regions[i];
                    lv_area_t area{origin.x1+r.x1, origin.y1+r.y1, origin.x1+r.x2, origin.y1+r.y2};
                    lv_obj_invalidate_area(_image[next], &area);
                }
            } else if (!pending->dirty.empty()) {
                lv_area_t area;
                lv_obj_get_coords(_image[next], &area);
                area.x2 = area.x1 + pending->dirty.x2;
                area.y2 = area.y1 + pending->dirty.y2;
                area.x1 += pending->dirty.x1;
                area.y1 += pending->dirty.y1;
                lv_obj_invalidate_area(_image[next], &area);
            }
            _force_full = false;
            _front = next; _fade_tick = now;
            ++_displayed;
            if (_benchmark.load() >= 2 && _benchmark.load() < 8) {
                if (_benchmark.load() == 4) {
                    _bench_cache_offset = (frame->index + _count.load() - _bench_cache_base.load()) % _count.load();
                    if (_bench_cache_offset == 7) _bench_cache_step = -1;
                    else if (!_bench_cache_offset) _bench_cache_step = 1;
                    _bench_cache_offset = static_cast<uint32_t>(static_cast<int>(_bench_cache_offset) + _bench_cache_step);
                    _selected = (_bench_cache_base.load() + _bench_cache_offset) % _count.load();
                } else _selected = _benchmark.load() == 3 || _benchmark.load() == 7 ?
                    (frame->index + _count.load() - 1) % _count.load() : (frame->index + 1) % _count.load();
                requestFrame(_selected);
            }
        }
    }
    freePending(pending);
    if (now - _stats_tick >= 5000) {
        // Routine console output can wait for the USB host while holding the
        // GUI lock. Explicit benchmarks retain their INFO-level reports.
        ESP_LOGD(TAG, "Display stats: %lu frames/%lums; frame %lu",
                 static_cast<unsigned long>(_displayed), static_cast<unsigned long>(now - _stats_tick),
                 static_cast<unsigned long>(_shown[0] ? _shown[0]->index : 0));
        _stats_tick = now; _displayed = 0;
    }
    esp_err_t motion_error = _motion_error.exchange(ESP_OK);
    if (motion_error != ESP_OK) {
        _tilt.store(false);
        updateModeControls();
        lv_label_set_text_fmt(_status, "QMI8658 unavailable (%s)\nTouch / Home still available", esp_err_to_name(motion_error));
        lv_obj_remove_flag(_status, LV_OBJ_FLAG_HIDDEN);
    }
    if (_tilt.load() && _benchmark.load() >= 8 && _count.load()) {
        const uint32_t index = _tilt_request.load();
        // Real Motion already submitted demand from its sampling task. The GUI
        // mirrors selection only; USB Motion diagnostics still originate here.
        if (index != _selected) {
            _selected = index;
            if (_benchmark.load() >= 8) {
                car_motion_trace_record(CAR_TRACE_TARGET, index, _epoch.load(),
                    static_cast<uint32_t>(_motion_rate_milli.load()));
                requestFrame(index);
            }
        }
    }
}
void CarDisplay::homeCallback(lv_event_t *event)
{
    static_cast<CarDisplay *>(lv_event_get_user_data(event))->notifyCoreClosed();
}
void CarDisplay::createControls(int width, int height)
{
    _overlay = lv_obj_create(_root);
    lv_obj_remove_style_all(_overlay);
    lv_obj_set_size(_overlay, width, height);
    lv_obj_center(_overlay);
    lv_obj_set_style_bg_color(_overlay, lv_color_hex(SETTINGS_BG), 0);
    lv_obj_set_style_bg_opa(_overlay, LV_OPA_COVER, 0);
    lv_obj_remove_flag(_overlay, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_EVENT_BUBBLE);

    lv_obj_t *panel = lv_obj_create(_overlay);
    lv_obj_remove_style_all(panel);
    lv_obj_set_size(panel, width, height);
    lv_obj_center(panel);
    lv_obj_set_style_bg_color(panel, lv_color_hex(SETTINGS_BG), 0);
    lv_obj_set_style_bg_opa(panel, LV_OPA_COVER, 0);
    lv_obj_set_style_text_color(panel, lv_color_white(), 0);
    lv_obj_set_style_text_font(panel, &lv_font_montserrat_18, 0);
    lv_obj_remove_flag(panel, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_EVENT_BUBBLE);

    lv_obj_t *heading = lv_label_create(panel);
    lv_label_set_text(heading, "Settings");
    lv_obj_set_style_text_font(heading, &lv_font_montserrat_24, 0);
    lv_obj_set_style_text_color(heading, lv_color_white(), 0);
    lv_obj_set_pos(heading, 24, 28);

    lv_obj_t *dismiss = lv_button_create(panel);
    lv_obj_remove_style_all(dismiss);
    lv_obj_set_size(dismiss, 56, 56);
    lv_obj_align(dismiss, LV_ALIGN_TOP_RIGHT, -16, 14);
    lv_obj_set_ext_click_area(dismiss, 8);
    lv_obj_set_style_radius(dismiss, 28, 0);
    lv_obj_set_style_bg_color(dismiss, lv_color_hex(SETTINGS_ACCENT), 0);
    lv_obj_set_style_bg_opa(dismiss, LV_OPA_COVER, 0);
    lv_obj_t *close_label = lv_label_create(dismiss);
    lv_label_set_text(close_label, LV_SYMBOL_CLOSE);
    lv_obj_set_style_text_font(close_label, &lv_font_montserrat_24, 0);
    lv_obj_set_style_text_color(close_label, lv_color_black(), 0);
    lv_obj_remove_flag(close_label, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_center(close_label);
    lv_obj_add_event_cb(dismiss, dismissCallback, LV_EVENT_CLICKED, this);

    const int card_width = width - 48;
    lv_obj_t *brightness = lv_obj_create(panel);
    lv_obj_remove_style_all(brightness);
    lv_obj_set_size(brightness, card_width, 104);
    lv_obj_set_pos(brightness, 24, 96);
    lv_obj_set_style_radius(brightness, 16, 0);
    lv_obj_set_style_bg_color(brightness, lv_color_hex(SETTINGS_BG), 0);
    lv_obj_set_style_bg_opa(brightness, LV_OPA_COVER, 0);
    lv_obj_set_style_border_color(brightness, lv_color_hex(SETTINGS_ACCENT), 0);
    lv_obj_set_style_border_opa(brightness, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(brightness, 4, 0);
    lv_obj_remove_flag(brightness, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_EVENT_BUBBLE);

    lv_obj_t *sun = lv_obj_create(brightness);
    lv_obj_remove_style_all(sun);
    lv_obj_remove_flag(sun, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(sun, 10, 10);
    lv_obj_set_pos(sun, 19, 39);
    lv_obj_set_style_radius(sun, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(sun, lv_color_hex(SETTINGS_ACCENT), 0);
    lv_obj_set_style_bg_opa(sun, LV_OPA_COVER, 0);
    static const lv_point_precise_t rays[8][2] = {
        {{24, 28}, {24, 33}}, {{24, 55}, {24, 60}},
        {{8, 44}, {13, 44}}, {{35, 44}, {40, 44}},
        {{12, 32}, {16, 36}}, {{32, 52}, {36, 56}},
        {{12, 56}, {16, 52}}, {{32, 36}, {36, 32}},
    };
    for (const auto &points : rays) {
        lv_obj_t *ray = lv_line_create(brightness);
        lv_line_set_points(ray, points, 2);
        lv_obj_set_style_line_width(ray, 2, 0);
        lv_obj_set_style_line_color(ray, lv_color_hex(SETTINGS_ACCENT), 0);
        lv_obj_set_style_line_rounded(ray, true, 0);
    }
    lv_obj_t *brightness_title = lv_label_create(brightness);
    lv_label_set_text(brightness_title, "Brightness");
    lv_obj_set_pos(brightness_title, 54, 20);
    _brightness_label = lv_label_create(brightness);
    lv_obj_set_style_text_font(_brightness_label, &lv_font_montserrat_16, 0);
    lv_obj_set_style_text_color(_brightness_label, lv_color_white(), 0);
    lv_obj_align(_brightness_label, LV_ALIGN_TOP_RIGHT, -18, 22);

    _brightness_slider = lv_slider_create(brightness);
    lv_obj_set_size(_brightness_slider, card_width - 80, 8);
    lv_obj_set_pos(_brightness_slider, 56, 72);
    lv_slider_set_range(_brightness_slider, 10, 100);
    lv_obj_set_style_bg_color(_brightness_slider, lv_color_hex(SETTINGS_MUTED), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(_brightness_slider, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_bg_color(_brightness_slider, lv_color_hex(SETTINGS_ACCENT), LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(_brightness_slider, lv_color_white(), LV_PART_KNOB);
    lv_obj_set_style_pad_all(_brightness_slider, 5, LV_PART_KNOB);
    lv_obj_add_event_cb(_brightness_slider, brightnessCallback, LV_EVENT_VALUE_CHANGED, this);
    lv_obj_add_event_cb(_brightness_slider, brightnessCallback, LV_EVENT_RELEASED, this);

    lv_obj_t *choices = lv_obj_create(panel);
    lv_obj_remove_style_all(choices);
    lv_obj_set_size(choices, card_width, 80);
    lv_obj_set_pos(choices, 24, height - 124);
    lv_obj_set_style_radius(choices, 16, 0);
    lv_obj_set_style_bg_color(choices, lv_color_hex(SETTINGS_MUTED), 0);
    lv_obj_set_style_bg_opa(choices, LV_OPA_COVER, 0);
    lv_obj_remove_flag(choices, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_EVENT_BUBBLE);
    const char *names[] = {LV_SYMBOL_REFRESH " Auto", "Touch", LV_SYMBOL_HOME " Home"};
    const int button_width = (card_width - 8) / 3;
    for (int i = 0; i < 3; ++i) {
        lv_obj_t *button = lv_button_create(choices);
        lv_obj_remove_style_all(button);
        lv_obj_set_size(button, button_width, 72);
        lv_obj_set_pos(button, 4 + i * button_width, 4);
        lv_obj_set_style_radius(button, 12, 0);
        lv_obj_set_style_bg_color(button, lv_color_hex(SETTINGS_MUTED), 0);
        lv_obj_set_style_bg_color(button, lv_color_hex(SETTINGS_ACCENT), LV_STATE_CHECKED);
        lv_obj_set_style_bg_opa(button, LV_OPA_COVER, 0);
        lv_obj_set_style_text_color(button, lv_color_white(), 0);
        lv_obj_set_style_text_color(button, lv_color_black(), LV_STATE_CHECKED);
        lv_obj_remove_flag(button, LV_OBJ_FLAG_EVENT_BUBBLE);
        lv_obj_t *label = lv_label_create(button);
        lv_label_set_text(label, names[i]);
        lv_obj_center(label);
        if (i == 0) _motion_button = button;
        if (i == 1) _touch_button = button;
        lv_obj_add_event_cb(button, i == 2 ? homeCallback : modeCallback, LV_EVENT_CLICKED, this);
    }
}
void CarDisplay::showControls(bool visible)
{
    if (visible) { _inertia.cancel(); _dragging = false; }
    _controls_visible.store(visible);
    if (!_overlay) return;
    if (visible) {
        const int value = std::clamp(bsp_car_get_awake_brightness(), 10, 100);
        lv_slider_set_value(_brightness_slider, value, LV_ANIM_OFF);
        lv_label_set_text_fmt(_brightness_label, "%d%%", value);
        updateModeControls();
        lv_obj_remove_flag(_overlay, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_add_flag(_overlay, LV_OBJ_FLAG_HIDDEN);
    }
}
void CarDisplay::updateModeControls()
{
    if (!_motion_button || !_touch_button) return;
    if (_tilt.load()) {
        lv_obj_add_state(_motion_button, LV_STATE_CHECKED);
        lv_obj_remove_state(_touch_button, LV_STATE_CHECKED);
    } else {
        lv_obj_remove_state(_motion_button, LV_STATE_CHECKED);
        lv_obj_add_state(_touch_button, LV_STATE_CHECKED);
    }
}
void CarDisplay::dismissCallback(lv_event_t *event)
{
    static_cast<CarDisplay *>(lv_event_get_user_data(event))->showControls(false);
}
void CarDisplay::brightnessCallback(lv_event_t *event)
{
    auto *app = static_cast<CarDisplay *>(lv_event_get_user_data(event));
    const int value = lv_slider_get_value(app->_brightness_slider);
    if (lv_event_get_code(event) == LV_EVENT_RELEASED) {
        ESP_LOGI(TAG, "Brightness selected: %d%%", bsp_car_get_awake_brightness());
        return;
    }
    const esp_err_t result = bsp_display_brightness_set(value);
    if (result == ESP_OK) lv_label_set_text_fmt(app->_brightness_label, "%d%%", value);
    else {
        ESP_LOGE(TAG, "Brightness change failed: %s", esp_err_to_name(result));
        const int previous = bsp_car_get_awake_brightness();
        lv_slider_set_value(app->_brightness_slider, previous, LV_ANIM_OFF);
        lv_label_set_text_fmt(app->_brightness_label, "%d%%", previous);
    }
}
void CarDisplay::modeCallback(lv_event_t *event)
{
    auto *app = static_cast<CarDisplay *>(lv_event_get_user_data(event));
    app->selectMotion(lv_event_get_target(event) == app->_motion_button);
    app->showControls(false);
}
bool CarDisplay::beginTouchTrace()
{
    if (!_root || !_count.load() || _stop.load() || _paused.load() ||
        _controls_visible.load() || _tilt.load() || _benchmark.load()) return false;
    _touch_trace.store(true);
    car_touch_trace_begin(_epoch.load());
    return true;
}
bool CarDisplay::autoRun(unsigned format, uint32_t view, int direction)
{
    if (format > 2 || (direction != -1 && direction != 1) || view >= _count.load() || !_root ||
        _stop.load() || _stopped.load() || _paused.load() || !_tilt.load() ||
        _controls_visible.load() || screen_power_is_off() || screen_power_menu_is_open() ||
        _benchmark.load() || _codec_requested.load() || _codec_running.load() ||
        _auto_codec_busy.load() || _auto_compare_pending.load() || !car_auto_profile_reset()) return false;
    _auto_prepare_active.store(false); _epoch.fetch_add(1); clearAutoReady();
    _auto_compare_view = view; _auto_direction = direction; _auto_running = true;
    _auto_diag_status.store(1);
    _auto_codec.store(format); _auto_codec_busy.store(true); _auto_compare_pending.store(true);
    if (_signal) xSemaphoreGive(_signal);
    return true;
}
void CarDisplay::selectMotion(bool motion)
{
    if (_auto_compare_pending.exchange(false)) { _auto_diag_status.store(4); resetAutoInput(); }
    if (motion) _inertia.cancel();
    bool changed = false;
    portENTER_CRITICAL(&_request_lock);
    if (_tilt.load() != motion) {
        _motion_rate_milli.store(0);
        _epoch.fetch_add(1);
        _tilt_anchor.store(_selected);
        _tilt_request.store(_selected);
        _tilt_session.fetch_add(1);
        _tilt.store(motion);
        queueFrameLocked(_selected);
        changed = true;
    }
    portEXIT_CRITICAL(&_request_lock);
    if (changed) {
        _touch_trace.store(false);
        _auto_running = motion;
        resetAutoInput();
        requestFrame(_selected);
        if (motion) car_motion_trace_begin(_epoch.load());
        else car_motion_trace_stop();
        if (_signal) xSemaphoreGive(_signal);
        ESP_LOGI(TAG, "Mode changed: %s", motion ? "Auto" : "Touch");
    }
    else if (motion && !_auto_running) setAutoDirection(_auto_direction);
    updateModeControls();
}
void CarDisplay::setAutoDirection(int direction)
{
    if (!_tilt.load() || !direction) return;
    const bool restart = _auto_direction != direction || !_auto_running;
    if (restart && _auto_compare_pending.exchange(false)) _auto_diag_status.store(4);
    if (restart) {
        portENTER_CRITICAL(&_request_lock);
        _epoch.fetch_add(1);
        _selected = _motion_presented_view.load();
        _tilt_request.store(_selected);
        _motion_rate_milli.store(0);
        queueFrameLocked(_selected);
        portEXIT_CRITICAL(&_request_lock);
        if (_signal) xSemaphoreGive(_signal);
        _auto_control.reset(lv_tick_get());
    }
    _auto_direction = direction; _auto_running = true;
    if (restart) { resetAutoInput(); requestFrame(_selected); }
}
void CarDisplay::touchCallback(lv_event_t *event)
{
    auto *app = static_cast<CarDisplay *>(lv_event_get_user_data(event));
    const lv_event_code_t code = lv_event_get_code(event);
    if (code == LV_EVENT_PRESSED) app->_codec_cancel.store(true);
    if (code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST) {
        if (code == LV_EVENT_RELEASED && app->_dragging && app->_gesture_moved &&
            !screen_power_is_off() && !screen_power_menu_is_open() &&
            !app->_controls_visible.load() && !app->_tilt.load())
            app->_inertia.release(lv_tick_get());
        else app->_inertia.cancel();
        if (code == LV_EVENT_RELEASED && app->_dragging && !app->_gesture_moved) {
            if (app->_tilt.load()) {
                if (app->_auto_running) {
                    app->_auto_running = false;
                    app->_auto_prepare_active.store(false); app->clearAutoReady();
                    app->_auto_control.reset(lv_tick_get());
                    app->_motion_rate_milli.store(0);
                    app->_selected = app->_motion_presented_view.load();
                    app->_tilt_request.store(app->_selected);
                    app->_epoch.fetch_add(1);
                    app->requestFrame(app->_selected);
                } else if (app->_auto_direction) app->setAutoDirection(app->_auto_direction);
                app->showControls(true);
            } else app->showControls(!app->_controls_visible.load());
        }
        app->_dragging = false;
        return;
    }
    if (code != LV_EVENT_PRESSED && code != LV_EVENT_PRESSING) return;
    lv_indev_t *input = lv_indev_active();
    if (!input) return;
    lv_point_t point; lv_indev_get_point(input, &point);
    if (code == LV_EVENT_PRESSED) {
        app->_inertia.press(lv_tick_get());
        if (app->_benchmark.load()) app->endBenchmark();
        app->_dragging = true; app->_gesture_moved = false;
        app->_last_x = app->_press_x = point.x; app->_press_y = point.y;
        app->_drag_pixels = 0;
        return;
    }
    if (!app->_dragging) return;
    if (!app->_gesture_moved) {
        if (std::abs(point.x - app->_press_x) < 8 && std::abs(point.y - app->_press_y) < 8) return;
        app->_gesture_moved = true;
        app->showControls(false);
        // A tap reveals controls without leaving Tilt. Only an actual drag
        // switches modes; invalidate once so continuous movement cannot starve frames.
        if (!app->_tilt.load()) app->selectMotion(false);
    }
    if (!app->_count.load()) return;
    if (app->_tilt.load()) {
        const int32_t delta = point.x - app->_last_x;
        if (std::abs(delta) >= 3 || (app->_auto_direction == 0 && point.x != app->_press_x)) {
            app->setAutoDirection((app->_auto_direction == 0 ? point.x - app->_press_x : delta) < 0 ? -1 : 1);
            app->_last_x = point.x;
        }
        return;
    }
    app->_inertia.sample(point.x - app->_last_x, lv_tick_get());
    app->_drag_pixels += point.x - app->_last_x;
    app->_last_x = point.x;
    const int32_t frames = app->_drag_pixels / 2;
    if (!frames) return;
    app->_drag_pixels %= 2;
    app->_tilt.store(false);
    const int64_t count = app->_count.load();
    app->_selected = car_frame_step(app->_selected, frames, count);
    app->requestFrame(app->_selected);
}
}

namespace esp_brookesia::apps {
#include "CarBenchmark.inc"
}
