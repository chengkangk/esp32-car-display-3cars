#pragma once
#include "CarPack.hpp"
#include "CarPerf.h"
#include "CarMotionReadPolicy.hpp"
#include "CarTouchReadPolicy.hpp"
#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"

// One owner of the FILE and staging buffer. Slots cannot be reused until the
// decoder releases them; at most one future read overlaps the current decode.
class CarReadPipeline {
public:
    struct Slot {
        uint8_t *data = nullptr;
        uint32_t index = UINT32_MAX, epoch = 0;
        size_t length = 0;
        int64_t elapsed = 0;
        esp_err_t error = ESP_OK;
        bool owned = false;
    };
    CarReadPipeline(CarPack &pack, uint8_t *first, size_t capacity)
        : pack_(pack), capacity_(capacity) { slots_[0].data = first; }
    bool start() {
        slots_[1].data = static_cast<uint8_t *>(heap_caps_malloc(capacity_, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
        jobs_ = xQueueCreate(2, sizeof(Slot *));
        ready_ = xQueueCreate(2, sizeof(Slot *));
        if (!slots_[1].data || !jobs_ || !ready_) return false;
        stopped_.store(false);
        if (xTaskCreatePinnedToCore(task, "car_sd_read", 4096, this, 2, nullptr, 0) != pdPASS) {
            stopped_.store(true); return false;
        }
        enabled_ = true; return true;
    }
    bool offer(uint32_t index, uint32_t epoch) {
        if (!enabled_) return false;
        for (auto &s : slots_) if (s.owned && s.index == index && s.epoch == epoch) return true;
        for (auto &s : slots_) if (!s.owned) {
            s.index = index; s.epoch = epoch; s.owned = true;
            Slot *p = &s;
            if (xQueueSend(jobs_, &p, 0) == pdTRUE) return true;
            s.owned = false; return false;
        }
        return false;
    }
    // Worker-only metadata query. The SD task changes payload/result fields,
    // never slot ownership or index; do not release an in-flight slot here.
    bool hasInput(uint32_t index, uint32_t epoch) const {
        for (const auto &s : slots_) if (s.owned && s.index == index && s.epoch == epoch) return true;
        return false;
    }
    Slot *take(uint32_t index, uint32_t epoch, const std::atomic<bool> &cancel,
               const std::atomic<uint32_t> *current_epoch = nullptr,
               const std::atomic<int32_t> *rate = nullptr, int32_t initial_rate = 0,
               const std::atomic<uint32_t> *requested = nullptr) {
        clearHeld(); // Mode/epoch changed: the exact-demand path owns no held slots.
        auto cancelled = [&]() {
            const int32_t current_rate = rate ? rate->load() : 0;
            return cancel.load() || (current_epoch && current_epoch->load() != epoch) ||
                (rate && (!current_rate || (current_rate > 0) != (initial_rate > 0))) ||
                (requested && requested->load() != UINT32_MAX && requested->load() != index);
        };
        if (cancelled()) return nullptr;
        if (!enabled_) {
            auto &s = slots_[0]; s.index = index; s.epoch = epoch;
            read(s); return &s;
        }
        offer(index, epoch);
        while (!cancelled()) {
            Slot *s = nullptr;
            if (xQueueReceive(ready_, &s, pdMS_TO_TICKS(10)) != pdTRUE) continue;
            if (s->index == index && s->epoch == epoch) return s;
            s->owned = false;
            offer(index, epoch);
        }
        return nullptr;
    }
    Slot *takeMotion(uint32_t index, uint32_t epoch, uint32_t count,
                     const std::atomic<uint32_t> &shown, const std::atomic<uint32_t> &target,
                     const std::atomic<int32_t> &rate, const std::atomic<uint32_t> &current_epoch,
                     const std::atomic<bool> &cancel) {
        const int32_t initial_rate = rate.load();
        if (!initial_rate) {
            clearMotionHeld();
            if (enabled_) pruneMotionJobs(0, 0, count, 0, epoch);
            return nullptr;
        }
        if (!enabled_) {
            if (cancel.load() || current_epoch.load() != epoch || !initial_rate) return nullptr;
            const uint32_t visible = shown.load(), wanted = target.load();
            if (car_motion_read_state(visible, index, wanted, count, initial_rate) != 1) index = wanted;
            if (car_motion_read_state(visible, index, wanted, count, initial_rate) != 1) return nullptr;
            return take(index, epoch, cancel);
        }
        bool initial_offer = true;
        while (!cancel.load()) {
            const int32_t speed = rate.load();
            if (current_epoch.load() != epoch || !speed || (speed > 0) != (initial_rate > 0)) {
                clearMotionHeld(); pruneMotionJobs(0, 0, count, 0, epoch); return nullptr;
            }
            const uint32_t visible = shown.load(), wanted = target.load();
            // Keep useful same-direction predictions, but remove queued work
            // that can no longer contribute. An in-flight read retains ownership.
            pruneMotionJobs(visible, wanted, count, speed, epoch);
            if (initial_offer) {
                if (car_motion_read_state(visible, index, wanted, count, speed) == 1) offer(index, epoch);
                initial_offer = false;
            }
            Slot *s = nullptr;
            while (xQueueReceive(ready_, &s, 0) == pdTRUE) hold(s);
            int best = -1, future = -1;
            uint32_t best_progress = 0, future_progress = UINT32_MAX;
            for (int i = 0; i < 2; ++i) if (held_[i]) {
                auto *candidate = held_[i];
                const int state = candidate->epoch == epoch ?
                    car_motion_read_state(visible, candidate->index, wanted, count, speed) : -1;
                if (state < 0) { car_perf_motion_read(false, false); candidate->owned = false; held_[i] = nullptr; continue; }
                const uint32_t progress = car_motion_read_progress(visible, candidate->index, count, speed);
                if (state == 1 && (best < 0 || progress > best_progress)) { best = i; best_progress = progress; }
                if (state == 0) {
                    // One future prediction is enough. Reserve the other slot
                    // for demand when a speed change leaves both predictions ahead.
                    if (future < 0 || progress < future_progress) {
                        if (future >= 0) {
                            car_perf_motion_read(false, false);
                            held_[future]->owned = false; held_[future] = nullptr;
                        }
                        future = i; future_progress = progress;
                    } else {
                        car_perf_motion_read(false, false);
                        candidate->owned = false; held_[i] = nullptr;
                    }
                }
            }
            if (best >= 0) {
                auto *selected = held_[best]; held_[best] = nullptr;
                // The GUI may not have presented selected yet. Do not decode a
                // less advanced ready/queued result and overwrite its pending view.
                for (auto &held : held_) if (held &&
                    car_motion_read_state(visible, held->index, wanted, count, speed) == 1) {
                    car_perf_motion_read(false, false);
                    held->owned = false; held = nullptr;
                }
                pruneMotionJobs(selected->index, wanted, count, speed, epoch);
                car_perf_motion_read(true, selected->index != wanted); return selected;
            }
            // During reversal the controller and GUI target may update in
            // separate ticks. Do not reread an old-direction target in that gap.
            if (car_motion_read_state(visible, wanted, wanted, count, speed) == 1) offer(wanted, epoch);
            if (xQueueReceive(ready_, &s, pdMS_TO_TICKS(5)) == pdTRUE) hold(s);
        }
        clearMotionHeld(); pruneMotionJobs(0, 0, count, 0, epoch); return nullptr;
    }
    void offerMotion(uint32_t index, uint32_t epoch, uint32_t count,
                      uint32_t shown, uint32_t target, int32_t rate) {
        if (!enabled_) return;
        pruneMotionJobs(shown, target, count, rate, epoch);
        const int state = car_motion_read_state(shown, index, target, count, rate);
        if (state < 0) return;
        if (state == 0) for (const auto &s : slots_) if (s.owned && s.epoch == epoch &&
            car_motion_read_state(shown, s.index, target, count, rate) == 0) return;
        offer(index, epoch);
    }
    void offerTouch(uint32_t index, uint32_t epoch) {
        if (!enabled_) return;
        pruneTouchJobs(index, epoch);
        offer(index, epoch);
    }
    Slot *takeTouch(uint32_t epoch, uint32_t count,
                    const std::atomic<uint32_t> &shown, const std::atomic<uint32_t> &target,
                    const std::atomic<int> &direction, const std::atomic<uint32_t> &current_epoch,
                    const std::atomic<bool> &cancel) {
        return takeLatest(epoch, count, shown, target, direction, current_epoch, cancel, nullptr);
    }
    Slot *takeMotionLatest(uint32_t epoch, uint32_t count,
                           const std::atomic<uint32_t> &shown, const std::atomic<uint32_t> &target,
                           const std::atomic<int> &direction, const std::atomic<int32_t> &rate,
                           const std::atomic<uint32_t> &current_epoch, const std::atomic<bool> &cancel) {
        return takeLatest(epoch, count, shown, target, direction, current_epoch, cancel, &rate);
    }
private:
    // Shared newest-demand scheduler. Only Motion adds a live stop/sign guard;
    // Touch retains its exact-target/reversal policy and existing slot reuse.
    Slot *takeLatest(uint32_t epoch, uint32_t count,
                     const std::atomic<uint32_t> &shown, const std::atomic<uint32_t> &target,
                     const std::atomic<int> &direction, const std::atomic<uint32_t> &current_epoch,
                     const std::atomic<bool> &cancel, const std::atomic<int32_t> *motion_rate) {
        const int32_t initial_rate = motion_rate ? motion_rate->load() : 0;
        auto cancelled = [&]() {
            const int32_t rate = motion_rate ? motion_rate->load() : 0;
            return cancel.load() || current_epoch.load() != epoch ||
                (motion_rate && (!rate || (rate > 0) != (initial_rate > 0)));
        };
        auto state = [&](uint32_t visible, uint32_t candidate, uint32_t wanted, int step) {
            return motion_rate ? car_motion_read_state(visible, candidate, wanted, count, initial_rate) :
                                 car_touch_read_state(visible, candidate, wanted, count, step);
        };
        auto count_read = [&](bool useful, bool reused) {
            if (motion_rate) car_perf_motion_read(useful, reused);
            else car_perf_touch_read(useful, reused);
        };
        if (cancelled()) {
            clearHeld();
            if (enabled_) pruneTouchJobs(UINT32_MAX, epoch);
            return nullptr;
        }
        if (!enabled_) {
            const uint32_t wanted = target.load();
            if (motion_rate && state(shown.load(), wanted, wanted, 0) != 1) return nullptr;
            auto &s = slots_[0]; s.index = wanted; s.epoch = epoch;
            read(s); return &s;
        }
        uint32_t queued_target = UINT32_MAX;
        while (!cancel.load()) {
            if (cancelled()) {
                clearHeld(); pruneTouchJobs(UINT32_MAX, epoch); return nullptr;
            }
            const uint32_t wanted = target.load(), visible = shown.load();
            const int step = motion_rate ? (initial_rate > 0 ? -1 : 1) : direction.load();
            if (wanted != queued_target) {
                // Remove only queued jobs. An in-flight FILE read retains its
                // slot until ready; neither its metadata nor pixels are touched.
                pruneTouchJobs(wanted, epoch);
                queued_target = wanted;
            }
            Slot *s = nullptr;
            while (xQueueReceive(ready_, &s, 0) == pdTRUE) hold(s);
            int best = -1, future = -1;
            uint32_t best_progress = 0, future_progress = UINT32_MAX;
            for (int i = 0; i < 2; ++i) if (held_[i]) {
                auto *candidate = held_[i];
                const int validity = candidate->epoch == epoch ?
                    state(visible, candidate->index, wanted, step) : -1;
                if (validity < 0) {
                    count_read(false, false);
                    candidate->owned = false; held_[i] = nullptr; continue;
                }
                const uint32_t progress = car_touch_progress(visible, candidate->index, count, step);
                if (validity == 1 && (best < 0 || candidate->index == wanted ||
                    (held_[best]->index != wanted && progress > best_progress))) {
                    best = i; best_progress = progress;
                }
                if (validity == 0) {
                    // Keep at most one future prediction, leaving a slot for
                    // current demand even when the finger stops or reverses.
                    if (future < 0 || progress < future_progress) {
                        if (future >= 0) { held_[future]->owned = false; held_[future] = nullptr; }
                        future = i; future_progress = progress;
                    } else { candidate->owned = false; held_[i] = nullptr; }
                }
            }
            if (best >= 0) {
                auto *selected = held_[best]; held_[best] = nullptr;
                // Do not publish a less advanced ready frame on the next
                // iteration while the GUI still has not presented this one.
                for (auto &held : held_) if (held &&
                    state(visible, held->index, wanted, step) == 1) {
                    held->owned = false; held = nullptr;
                }
                count_read(true, selected->index != wanted); return selected;
            }
            if (!motion_rate || state(visible, wanted, wanted, step) == 1) offer(wanted, epoch);
            if (xQueueReceive(ready_, &s, pdMS_TO_TICKS(5)) == pdTRUE) hold(s);
        }
        clearHeld();
        if (motion_rate) pruneTouchJobs(UINT32_MAX, epoch);
        return nullptr;
    }
public:
    void release(Slot *s) { if (s) s->owned = false; }
    ~CarReadPipeline() {
        stop_.store(true);
        // Join before the caller destroys CarPack or the original input buffer.
        while (!stopped_.load()) vTaskDelay(pdMS_TO_TICKS(10));
        if (jobs_) vQueueDelete(jobs_);
        if (ready_) vQueueDelete(ready_);
        heap_caps_free(slots_[1].data);
    }
private:
    void clearMotionHeld() {
        for (auto &s : held_) if (s) {
            car_perf_motion_read(false, false); s->owned = false; s = nullptr;
        }
    }
    void pruneMotionJobs(uint32_t shown, uint32_t target, uint32_t count,
                          int32_t rate, uint32_t epoch) {
        Slot *queued[2] = {}, *keep[2] = {}, *s = nullptr;
        unsigned n = 0, kept = 0;
        while (n < 2 && xQueueReceive(jobs_, &s, 0) == pdTRUE) queued[n++] = s;
        bool other_future = false;
        for (const auto &slot : slots_) if (slot.owned && slot.epoch == epoch &&
            car_motion_read_state(shown, slot.index, target, count, rate) == 0) {
            bool pending = false;
            for (unsigned i = 0; i < n; ++i) if (queued[i] == &slot) pending = true;
            if (!pending) other_future = true;
        }
        int future = -1;
        uint32_t future_progress = UINT32_MAX;
        for (unsigned i = 0; i < n; ++i) {
            const int state = queued[i]->epoch == epoch ?
                car_motion_read_state(shown, queued[i]->index, target, count, rate) : -1;
            if (state == 1) keep[kept++] = queued[i];
            else if (state == 0 && !other_future) {
                const uint32_t progress = car_motion_read_progress(shown, queued[i]->index, count, rate);
                if (future < 0 || progress < future_progress) { future = int(i); future_progress = progress; }
            }
        }
        if (future >= 0) keep[kept++] = queued[future];
        if (kept == 2 && car_motion_read_progress(shown, keep[0]->index, count, rate) <
            car_motion_read_progress(shown, keep[1]->index, count, rate) &&
            car_motion_read_state(shown, keep[1]->index, target, count, rate) == 1) {
            auto *first = keep[0]; keep[0] = keep[1]; keep[1] = first;
        }
        for (unsigned i = 0; i < n; ++i) {
            bool retained = false;
            for (unsigned j = 0; j < kept; ++j) if (queued[i] == keep[j]) retained = true;
            if (!retained) { queued[i]->owned = false; car_perf_motion_drop(CAR_MOTION_QUEUED); }
        }
        for (unsigned i = 0; i < kept; ++i)
            if (xQueueSend(jobs_, &keep[i], 0) != pdTRUE) {
                keep[i]->owned = false; car_perf_motion_drop(CAR_MOTION_QUEUED);
            }
    }
    void hold(Slot *s) {
        for (auto &held : held_) if (!held) { held = s; return; }
        // Two owned slots make this unreachable, but never strand a slot.
        s->owned = false;
    }
    void pruneTouchJobs(uint32_t wanted, uint32_t epoch) {
        Slot *keep[2] = {}, *s = nullptr;
        unsigned n = 0;
        for (unsigned i = 0; i < 2 && xQueueReceive(jobs_, &s, 0) == pdTRUE; ++i) {
            if (s->index == wanted && s->epoch == epoch) keep[n++] = s;
            else s->owned = false;
        }
        for (unsigned i = 0; i < n; ++i)
            if (xQueueSend(jobs_, &keep[i], 0) != pdTRUE) keep[i]->owned = false;
    }
    void clearHeld() {
        for (auto &s : held_) if (s) { s->owned = false; s = nullptr; }
    }
    void read(Slot &s) {
        const int64_t start = esp_timer_get_time();
        car_motion_trace_record(CAR_TRACE_READ_BEGIN, s.index, s.epoch, pack_.frameBytes(s.index));
        s.length = 0;
        s.error = pack_.readFrame(s.index, s.data, capacity_, s.length);
        s.elapsed = esp_timer_get_time() - start;
        car_perf_read(s.elapsed, s.error == ESP_OK);
        car_motion_trace_record(CAR_TRACE_READ_END, s.index, s.epoch, static_cast<uint32_t>(s.elapsed));
    }
    static void task(void *context) {
        auto &p = *static_cast<CarReadPipeline *>(context);
        while (!p.stop_.load()) {
            Slot *s = nullptr;
            if (xQueueReceive(p.jobs_, &s, pdMS_TO_TICKS(10)) != pdTRUE) continue;
            if (p.stop_.load()) break;
            p.read(*s);
            // There are exactly two slots and ready has capacity two.
            xQueueSend(p.ready_, &s, 0);
        }
        p.stopped_.store(true, std::memory_order_release);
        vTaskDelete(nullptr);
    }
    CarPack &pack_;
    size_t capacity_;
    Slot slots_[2];
    Slot *held_[2] = {};
    QueueHandle_t jobs_ = nullptr, ready_ = nullptr;
    std::atomic<bool> stop_{false}, stopped_{true};
    bool enabled_ = false;
};
