#pragma once
#include <atomic>
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/queue.h"
#include "lvgl.h"
#include "CarPerf.h"
#include "CarTouchInertia.hpp"
#include "systems/phone/esp_brookesia_phone_app.hpp"

namespace esp_brookesia::apps {
class CarDisplay final : public systems::phone::App {
public:
    static CarDisplay *requestInstance();
    bool materialInUse() const { return !_stopped.load(); }
    bool benchmark(unsigned mode); // Local USB, called with BSP/LVGL lock held.
protected:
    CarDisplay();
    bool init() override;
    bool deinit() override;
    bool run() override;
    bool back() override;
    bool close() override;
    bool pause() override;
    bool resume() override;
private:
    struct Frame {
        lv_image_dsc_t image = {};
        uint8_t *pixels = nullptr;
        uint32_t epoch = 0;
        esp_err_t error = ESP_OK;
        uint32_t index = 0;
        size_t capacity = 0;
        CarDisplay *owner = nullptr;
        std::atomic<uint32_t> references{1};
    };
    static void workerTask(void *context);
    static void motionTask(void *context);
    static void timerCallback(lv_timer_t *timer);
    static void touchCallback(lv_event_t *event);
    static void homeCallback(lv_event_t *event);
    static void modeCallback(lv_event_t *event);
    static void dismissCallback(lv_event_t *event);
    static void brightnessCallback(lv_event_t *event);
    static void freeFrame(Frame *frame);
    void workerLoop();
    void motionLoop();
    void tick();
    void releaseUi();
    void requestFrame(uint32_t index);
    void showControls(bool visible);
    void createControls(int width, int height);
    void updateModeControls();
    void selectMotion(bool motion);
    void endBenchmark(bool completed = false);
    void reportPerformance(const char *mode, const car_perf_stats_t *cutoff = nullptr);
    std::atomic<unsigned> _benchmark{0};
    Frame *_ram[2] = {};
    uint32_t _bench_start = 0, _bench_report = 0, _bench_completed = 0, _bench_saved = 0;
    uint32_t _bench_measure_start = 0;
    std::atomic<uint32_t> _bench_cache_base{0};
    uint32_t _bench_cache_offset = 0;
    int _bench_cache_step = 1;
    bool _bench_presented = false, _bench_saved_motion = false;
    car_perf_stats_t _perf_start = {}, _perf_previous = {};
    SemaphoreHandle_t _signal = nullptr;
    QueueHandle_t _recycled = nullptr;
    std::atomic<bool> _stop{false}, _stopped{true}, _paused{false};
    std::atomic<bool> _tilt{false}, _motion_stopped{true};
    std::atomic<uint32_t> _tilt_anchor{0}, _tilt_request{0}, _tilt_session{0};
    std::atomic<esp_err_t> _motion_error{ESP_OK};
    std::atomic<uint32_t> _requested{0}, _count{0}, _epoch{0};
    std::atomic<uint32_t> _latest_requested{0};
    std::atomic<int> _prefetch_direction{1};
    uint32_t _previous_request = UINT32_MAX;
    std::atomic<Frame *> _pending{nullptr};
    lv_obj_t *_root = nullptr, *_image[2] = {}, *_status = nullptr;
    lv_obj_t *_overlay = nullptr, *_motion_button = nullptr, *_touch_button = nullptr;
    lv_obj_t *_brightness_slider = nullptr, *_brightness_label = nullptr;
    lv_timer_t *_timer = nullptr;
    Frame *_shown[2] = {};
    uint32_t _cycle_tick = 0, _fade_tick = 0, _selected = 0;
    uint32_t _stats_tick = 0, _displayed = 0;
    lv_display_rotation_t _previous_rotation = LV_DISPLAY_ROTATION_0;
    uint8_t _front = 0;
    std::atomic<bool> _controls_visible{false};
    bool _ui_was_gated = false;
    bool _dragging = false, _gesture_moved = false;
    CarTouchInertia _inertia;
    int32_t _last_x = 0, _press_x = 0, _press_y = 0, _drag_pixels = 0;
};
}
