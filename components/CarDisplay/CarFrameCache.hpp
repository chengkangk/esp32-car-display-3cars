#pragma once
#include <cstddef>
#include <cstdint>

// Worker-owned LRU metadata. Values are immutable frame pointers; ownership is
// managed by CarDisplay's references, not by this container. No heap allocation.
template<typename T, size_t N> class CarFrameCache {
    struct Entry { uint32_t key = 0, age = 0; T value{}; bool used = false; };
    Entry entries[N]{};
    uint32_t clock = 0;
    constexpr uint32_t stamp() {
        if (clock == UINT32_MAX) {
            for (auto &entry : entries) entry.age /= 2;
            clock /= 2;
        }
        return ++clock;
    }
public:
    constexpr T peek(uint32_t key) const {
        for (const auto &entry : entries) if (entry.used && entry.key == key) return entry.value;
        return {};
    }
    constexpr T find(uint32_t key) {
        for (auto &entry : entries) if (entry.used && entry.key == key) {
            entry.age = stamp(); return entry.value;
        }
        return {};
    }
    constexpr T insert(uint32_t key, T value) {
        size_t slot = 0;
        for (size_t i = 0; i < N; ++i) {
            if (!entries[i].used || entries[i].key == key) { slot = i; break; }
            if (entries[i].age < entries[slot].age) slot = i;
        }
        T previous = entries[slot].used ? entries[slot].value : T{};
        entries[slot] = {key, stamp(), value, true};
        return previous;
    }
    constexpr T pop() {
        for (auto &entry : entries) if (entry.used) {
            T value = entry.value; entry = {}; return value;
        }
        return {};
    }
};

constexpr uint32_t car_neighbor(uint32_t index, int step, uint32_t count) {
    if (!count) return 0;
    const int64_t value = static_cast<int64_t>(index) + step;
    const int64_t wrapped = value % count;
    return static_cast<uint32_t>(wrapped < 0 ? wrapped + count : wrapped);
}
constexpr int car_request_direction(uint32_t previous, uint32_t next, uint32_t count, int fallback) {
    if (!count || previous >= count || previous == next) return fallback;
    const uint32_t delta = (next + count - previous) % count;
    return delta <= count / 2 ? 1 : -1;
}
constexpr bool car_cache_admit(size_t free_bytes) { return free_bytes >= 2 * 1024 * 1024; }
constexpr bool car_prefetch_admit(size_t free_bytes, size_t output_bytes) {
    return free_bytes >= output_bytes && car_cache_admit(free_bytes - output_bytes);
}
