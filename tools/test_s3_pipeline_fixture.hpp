#pragma once
// Host-only storage barriers around the production two-slot pipeline.
#include "../components/CarDisplay/CarReadPipeline.hpp"
#include <algorithm>
#include <future>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <vector>

namespace car_pipeline_test {
inline void require(bool ok, const char *message) {
    if (!ok) throw std::runtime_error(message);
}
struct Storage {
    std::mutex mutex;
    std::condition_variable changed;
    std::vector<uint32_t> reads;
    unsigned permits = 0;
    bool all = false;
    void waitReads(size_t count) {
        std::unique_lock<std::mutex> lock(mutex);
        require(changed.wait_for(lock, std::chrono::seconds(3), [&] { return reads.size() >= count; }),
            "Timed out waiting for the storage reader");
    }
    void release(bool everything = false) {
        std::lock_guard<std::mutex> lock(mutex);
        ++permits; all = everything; changed.notify_all();
    }
};
inline Storage *storage = nullptr;
struct Fixture {
    Storage disk;
    CarPack pack;
    uint8_t input[32]{};
    std::unique_ptr<CarReadPipeline> pipeline;
    QueueHandle_t ready = nullptr;
    std::atomic<uint32_t> shown{100}, target{105}, epoch{1};
    std::atomic<int> direction{1};
    std::atomic<int32_t> rate{40000};
    std::atomic<bool> stop{false};
    explicit Fixture(bool asynchronous = true) {
        storage = &disk;
        pipeline = std::make_unique<CarReadPipeline>(pack, input, sizeof(input));
        if (asynchronous) {
            require(pipeline->start(), "Pipeline did not start");
            ready = test_last_created_queue;
        }
    }
    ~Fixture() { disk.release(true); pipeline.reset(); storage = nullptr; }
    CarReadPipeline::Slot *take() {
        return pipeline->takeTouch(1, 720, shown, target, direction, epoch, stop);
    }
    void accept(CarReadPipeline::Slot *s, uint32_t expected) {
        require(s && s->index == expected && s->error == ESP_OK, "Wrong pipeline frame");
        require(s->length == 1 && s->data[0] == uint8_t(expected), "Slot buffer was overwritten");
        pipeline->release(s); shown.store(expected);
    }
    void waitReady(size_t count) {
        std::unique_lock<std::mutex> lock(ready->mutex);
        require(ready->ready.wait_for(lock, std::chrono::seconds(3), [&] {
            return ready->values.size() >= count;
        }), "Timed out waiting for ready slots");
    }
    void waitConsumer(unsigned previous_waits) {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(3);
        while (test_blocking_queue_waits.load() == previous_waits) {
            if (std::chrono::steady_clock::now() >= deadline) {
                stop.store(true); require(false, "Motion consumer did not enter its wait loop");
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
    }
    std::future<CarReadPipeline::Slot *> startMotion(uint32_t index) {
        return std::async(std::launch::async, [&, index] {
            return pipeline->takeMotion(index, 1, 720, shown, target, rate, epoch, stop);
        });
    }
    std::future<CarReadPipeline::Slot *> startMotionLatest() {
        return std::async(std::launch::async, [&] {
            return pipeline->takeMotionLatest(1, 720, shown, target, direction, rate, epoch, stop);
        });
    }
    CarReadPipeline::Slot *takeMotionLatest() {
        auto pending = startMotionLatest(); return finishMotion(pending);
    }
    CarReadPipeline::Slot *finishMotion(std::future<CarReadPipeline::Slot *> &pending) {
        if (pending.wait_for(std::chrono::seconds(3)) != std::future_status::ready) {
            stop.store(true); pending.wait();
            require(false, "Motion demand starved behind future slots");
        }
        return pending.get();
    }
    CarReadPipeline::Slot *takeMotion(uint32_t index) {
        auto pending = startMotion(index); return finishMotion(pending);
    }
};
}

inline esp_err_t CarPack::readFrame(uint32_t index, uint8_t *buffer, size_t capacity, size_t &length) {
    auto &disk = *car_pipeline_test::storage;
    std::unique_lock<std::mutex> lock(disk.mutex);
    disk.reads.push_back(index); disk.changed.notify_all();
    if (!disk.changed.wait_for(lock, std::chrono::seconds(3), [&] { return disk.all || disk.permits; }))
        return ESP_FAIL;
    if (!disk.all) --disk.permits;
    if (!capacity) return ESP_FAIL;
    buffer[0] = uint8_t(index); length = 1; return ESP_OK;
}
inline void CarPack::close() {}
extern "C" inline void car_perf_read(uint32_t, bool) {}
extern "C" inline void car_perf_motion_read(bool, bool) {}
extern "C" inline void car_perf_motion_drop(car_motion_drop_stage_t) {}
extern "C" inline void car_perf_touch_read(bool, bool) {}
extern "C" inline void car_motion_trace_record(car_trace_stage_t, uint32_t, uint32_t, uint32_t) {}
