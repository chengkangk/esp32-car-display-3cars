#pragma once
// Host-only queue/task shims for exercising the real two-slot pipeline.
#include <chrono>
#include <atomic>
#include <condition_variable>
#include <cstddef>
#include <cstring>
#include <deque>
#include <mutex>
#include <thread>
using TickType_t = unsigned;
constexpr int pdTRUE = 1, pdFALSE = 0, pdPASS = 1;
constexpr TickType_t pdMS_TO_TICKS(unsigned ms) { return ms; }
struct TestQueue {
    explicit TestQueue(size_t count) : capacity(count) {}
    size_t capacity;
    std::deque<void *> values;
    std::mutex mutex;
    std::condition_variable ready;
};
using QueueHandle_t = TestQueue *;
inline QueueHandle_t test_last_created_queue = nullptr;
inline std::atomic<unsigned> test_blocking_queue_waits{0};
inline QueueHandle_t xQueueCreate(unsigned count, size_t bytes) {
    test_last_created_queue = bytes == sizeof(void *) ? new TestQueue(count) : nullptr;
    return test_last_created_queue;
}
inline int xQueueSend(QueueHandle_t q, const void *item, TickType_t) {
    std::lock_guard<std::mutex> lock(q->mutex);
    if (q->values.size() == q->capacity) return pdFALSE;
    void *value; std::memcpy(&value, item, sizeof(value));
    q->values.push_back(value); q->ready.notify_one(); return pdTRUE;
}
inline int xQueueReceive(QueueHandle_t q, void *item, TickType_t ticks) {
    std::unique_lock<std::mutex> lock(q->mutex);
    if (q->values.empty() && ticks) {
        ++test_blocking_queue_waits;
        q->ready.wait_for(lock, std::chrono::milliseconds(ticks), [&] { return !q->values.empty(); });
    }
    if (q->values.empty()) return pdFALSE;
    void *value = q->values.front(); q->values.pop_front();
    std::memcpy(item, &value, sizeof(value)); return pdTRUE;
}
inline void vQueueDelete(QueueHandle_t q) { delete q; }
inline int xTaskCreatePinnedToCore(void (*task)(void *), const char *, unsigned,
                                   void *context, unsigned, void *, int) {
    std::thread([=] { task(context); }).detach(); return pdPASS;
}
inline void vTaskDelay(TickType_t ticks) { std::this_thread::sleep_for(std::chrono::milliseconds(ticks)); }
inline void vTaskDelete(void *) {}
