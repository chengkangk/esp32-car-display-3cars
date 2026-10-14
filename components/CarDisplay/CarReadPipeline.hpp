#pragma once
#include "CarPack.hpp"
#include "CarPerf.h"
#include "CarMotionReadPolicy.hpp"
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
    Slot *take(uint32_t index, uint32_t epoch, const std::atomic<bool> &cancel) {
        clearHeld(); // Mode/epoch changed: the exact-demand path owns no held slots.
        if (!enabled_) {
            auto &s = slots_[0]; s.index = index; s.epoch = epoch;
            read(s); return &s;
        }
        offer(index, epoch);
        while (!cancel.load()) {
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
        if (!enabled_) return take(index, epoch, cancel);
        const int32_t initial_rate = rate.load();
        offer(index, epoch);
        while (!cancel.load()) {
            const int32_t speed = rate.load();
            if (current_epoch.load() != epoch || !speed || (speed > 0) != (initial_rate > 0)) {
                clearHeld(); return nullptr;
            }
            Slot *s = nullptr;
            while (xQueueReceive(ready_, &s, 0) == pdTRUE) {
                for (auto &held : held_) if (!held) { held = s; break; }
            }
            const uint32_t visible = shown.load(), wanted = target.load();
            int best = -1;
            uint32_t best_progress = 0;
            for (int i = 0; i < 2; ++i) if (held_[i]) {
                auto *candidate = held_[i];
                const int state = candidate->epoch == epoch ?
                    car_motion_read_state(visible, candidate->index, wanted, count, speed) : -1;
                if (state < 0) { car_perf_motion_read(false, false); candidate->owned = false; held_[i] = nullptr; continue; }
                const uint32_t progress = car_motion_read_progress(visible, candidate->index, count, speed);
                if (state == 1 && (best < 0 || progress > best_progress)) { best = i; best_progress = progress; }
            }
            if (best >= 0) {
                auto *selected = held_[best]; held_[best] = nullptr;
                car_perf_motion_read(true, selected->index != wanted); return selected;
            }
            // Keep an early prediction until demand reaches it. The other slot
            // may prepare exact demand; neither slot is re-read just for a +/-1 miss.
            offer(wanted, epoch);
            if (xQueueReceive(ready_, &s, pdMS_TO_TICKS(5)) == pdTRUE)
                for (auto &held : held_) if (!held) { held = s; break; }
        }
        clearHeld(); return nullptr;
    }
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
    void clearHeld() {
        for (auto &s : held_) if (s) { s->owned = false; s = nullptr; }
    }
    void read(Slot &s) {
        const int64_t start = esp_timer_get_time();
        s.length = 0;
        s.error = pack_.readFrame(s.index, s.data, capacity_, s.length);
        s.elapsed = esp_timer_get_time() - start;
        car_perf_read(s.elapsed, s.error == ESP_OK);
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
