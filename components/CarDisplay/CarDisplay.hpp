#pragma once
#include <atomic>
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/queue.h"
#include "lvgl.h"
#include "CarPerf.h"
#include "CarTouchInertia.hpp"
#include "CarAutoSchedule.hpp"
#include "CarAutoReady.hpp"
#include "CarDirtyRegion.hpp"
#include "systems/phone/esp_brookesia_phone_app.hpp"

namespace esp_brookesia::apps {
class CarDisplay final : public systems::phone::App {
public:
    static CarDisplay *requestInstance();
    bool materialInUse() const { return !_stopped.load(); }
    bool beginTouchTrace(); // Caller holds the LVGL lock.
    void endTouchTrace() { _touch_trace.store(false); }
    bool benchmark(unsigned mode); // Local USB, called with BSP/LVGL lock held.
    bool autoRun(unsigned format, uint32_t view, int direction); // Local USB diagnostic; GUI lock held.
    unsigned autoRunStatus() const { return _auto_diag_status.load(); } // 0 idle,1 pending,2 capture started,3 error,4 cancelled
    bool codecBenchmark(bool prepare = false, bool verify = false) {
        if (_stopped.load() || _benchmark.load() || _codec_requested.load() || _codec_running.load() ||
            car_auto_profile_busy() || _auto_codec_busy.load() || _auto_compare_pending.load()) return false;
        _codec_cancel.store(false); _codec_prepare.store(prepare); _codec_verify.store(verify);
        _codec_requested.store(true); xSemaphoreGive(_signal); return true;
    }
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
    struct Pending { Frame *frame = nullptr, *base = nullptr; CarDirtyRegion dirty; CarDirtyPlan plan; bool banded = false; };
    static void freePending(Pending *pending);
    void publishFrame(Frame *frame, bool auto_prepared = false, uint32_t due = 0);
    void clearAutoReady(); // Detach under the lock, release references outside it.
    void workerLoop();
    void motionLoop();
    void tick();
    void releaseUi();
    void requestFrame(uint32_t index);
    void queueFrameLocked(uint32_t index); // Caller holds _request_lock; no I/O or GUI calls.
    void requestMotionFrame(uint32_t index, int32_t rate, uint32_t session, uint32_t epoch);
    void showControls(bool visible);
    void createControls(int width, int height);
    void updateModeControls();
    void selectMotion(bool motion);
    void setAutoDirection(int direction);
    void resetAutoInput(uint32_t anchor = UINT32_MAX); // GUI caller; default displayed view.
    void endBenchmark(bool completed = false);
    void reportPerformance(const char *mode, const car_perf_stats_t *cutoff = nullptr);
    std::atomic<unsigned> _benchmark{0};
    std::atomic<bool> _codec_requested{false}, _codec_running{false}, _codec_cancel{false};
    std::atomic<bool> _codec_prepare{false}, _using_qoi{false}, _qoi_available{false};
    std::atomic<bool> _codec_verify{false};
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
    std::atomic<bool> _touch_trace{false};
    std::atomic<bool> _tilt{false}, _motion_stopped{true};
    std::atomic<uint32_t> _tilt_anchor{0}, _tilt_request{0}, _tilt_session{0};
    std::atomic<int32_t> _motion_rate_milli{0};
    std::atomic<uint32_t> _motion_presented_view{0};
    std::atomic<uint32_t> _presented_epoch{UINT32_MAX};
    std::atomic<esp_err_t> _motion_error{ESP_OK};
    std::atomic<uint32_t> _requested{0}, _count{0}, _epoch{0};
    std::atomic<uint32_t> _latest_requested{0};
    std::atomic<int> _prefetch_direction{1};
    portMUX_TYPE _request_lock = portMUX_INITIALIZER_UNLOCKED;
    uint32_t _previous_request = UINT32_MAX;
    std::atomic<Pending *> _pending{nullptr};
    CarAutoReady<Pending *> _auto_ready;
    std::atomic<uint32_t> _auto_origin_tick{0}, _auto_origin_view{0};
    std::atomic<bool> _auto_prepare_active{false};
    std::atomic<unsigned> _auto_codec{0}; // 0 preferred, 1 JPEG, 2 require QOI; Auto only.
    std::atomic<bool> _auto_codec_busy{false}, _auto_compare_pending{false};
    std::atomic<unsigned> _auto_diag_status{0};
    uint32_t _auto_compare_view = 0;
    uint32_t _auto_next_due = 0;
    bool _auto_starved = false;
    portMUX_TYPE _pending_lock = portMUX_INITIALIZER_UNLOCKED;
    portMUX_TYPE _comparison_lock = portMUX_INITIALIZER_UNLOCKED;
    Frame *_comparison_frame = nullptr; // weak pointer protected until retained
    struct DirtyMemo { uint32_t epoch=UINT32_MAX, from=0, to=0; CarDirtyPlan plan; };
    DirtyMemo _dirty_memo[16]; // worker-only, immutable pixels for each view/epoch
    unsigned _dirty_memo_next = 0;
    lv_image_dsc_t _display_image = {};
    bool _force_full = true;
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
    bool _auto_running = false;
    int _auto_direction = 1; // Right swipe direction (counterclockwise) until changed.
    CarAutoControl _auto_control; // GUI-only constant-speed target producer.
    CarTouchInertia _inertia;
    int32_t _last_x = 0, _press_x = 0, _press_y = 0, _drag_pixels = 0;
};
}
