#include "../components/CarDisplay/CarRotate565.h"
#include "../components/CarDisplay/CarReadPlan.hpp"
#include "../components/CarDisplay/CarFrameCache.hpp"

// Compile-time comparison against inverse destination coordinates, including
// source padding, destination padding and guard pixels. Uses the actual header
// copied into esp_lvgl_port, rather than a Python reimplementation.
template<int W, int H, int SP, int DP> constexpr bool rotation(bool r270, bool swap)
{
    uint16_t src[(W + SP) * H]{};
    uint16_t dst[(H + DP) * W + 2]{};
    for (auto &pixel : dst) pixel = 0xdead;
    for (int y = 0; y < H; ++y) for (int x = 0; x < W; ++x)
        src[y * (W + SP) + x] = static_cast<uint16_t>((x * 419 + y * 137 + 0x1234) & 0xffff);
    car_rotate565_rows(src, dst + 1, W, H, (W + SP) * 2, (H + DP) * 2, r270, swap);
    if (dst[0] != 0xdead || dst[(H + DP) * W + 1] != 0xdead) return false;
    for (int y = 0; y < W; ++y) for (int x = 0; x < H + DP; ++x) {
        uint16_t expected = 0xdead;
        if (x < H) {
            const int sx = r270 ? y : W - y - 1;
            const int sy = r270 ? H - x - 1 : x;
            expected = src[sy * (W + SP) + sx];
            if (swap) expected = static_cast<uint16_t>((expected << 8) | (expected >> 8));
        }
        if (dst[1 + y * (H + DP) + x] != expected) return false;
    }
    return true;
}
static_assert(rotation<1, 1, 0, 0>(false, false));
static_assert(rotation<1, 9, 2, 3>(true, true));
static_assert(rotation<11, 1, 3, 2>(false, true));
static_assert(rotation<19, 13, 5, 7>(false, false));
static_assert(rotation<19, 13, 5, 7>(false, true));
static_assert(rotation<19, 13, 5, 7>(true, false));
static_assert(rotation<19, 13, 5, 7>(true, true));
static_assert(rotation<448, 24, 0, 0>(true, true));
static_assert(rotation<368, 30, 0, 0>(false, true));
static_assert(rotation<448, 32, 0, 0>(true, true));
static_assert(rotation<368, 40, 0, 0>(false, true));
static_assert(rotation<448, 48, 0, 0>(true, true));
static_assert(rotation<368, 60, 0, 0>(false, true));

constexpr bool read_spans(uint32_t offset, size_t length, uint32_t total, uint32_t sector)
{
    uint32_t done = 0;
    while (length) {
        const auto p = car_read_plan(offset, length, total, sector, 8192);
        if (!p.copy_bytes || p.start % sector || p.read_bytes > 8192 ||
            p.start > total || p.read_bytes > total - p.start ||
            p.skip + p.copy_bytes > p.read_bytes || p.start + p.skip != offset ||
            (p.read_bytes % sector && p.start + p.read_bytes != total)) return false;
        // Every copied source position must match the caller's exact offset.
        for (size_t i = 0; i < p.copy_bytes; ++i)
            if (p.start + p.skip + i != offset + i) return false;
        offset += p.copy_bytes; length -= p.copy_bytes; ++done;
        if (done > 100) return false;
    }
    return true;
}
static_assert(read_spans(64, 11520, 38642277, 512));
static_assert(read_spans(511, 65536, 100000, 512));
static_assert(read_spans(4095, 65536, 100000, 4096));
static_assert(read_spans(99997, 3, 100000, 512));
static_assert(read_spans(0, 1, 1, 512));
static_assert(!car_read_plan(10, 91, 100, 512, 8192).read_bytes);
static_assert(!car_read_plan(101, 1, 100, 512, 8192).read_bytes);
static_assert(!car_read_plan(0, 1, 100, 0, 8192).read_bytes);
static_assert(!car_read_plan(0, 1, 100, 512, 100).read_bytes);

constexpr bool cache_lifetime() {
    CarFrameCache<unsigned, 3> cache;
    if (cache.peek(0) || cache.insert(0, 100) || cache.insert(719, 200) || cache.insert(1, 300)) return false;
    if (cache.find(0) != 100 || cache.insert(2, 400) != 200) return false;
    if (cache.peek(719) || cache.peek(1) != 300 || cache.peek(2) != 400) return false;
    if (cache.insert(0, 500) != 100 || cache.find(0) != 500) return false;
    unsigned released = 0, sum = 0;
    while (unsigned frame = cache.pop()) { ++released; sum += frame; }
    return released == 3 && sum == 1200 && !cache.find(0) && !cache.peek(2);
}
static_assert(cache_lifetime());
static_assert(car_neighbor(0, -1, 720) == 719);
static_assert(car_neighbor(719, 2, 720) == 1);
static_assert(car_neighbor(0, -1441, 720) == 719);
static_assert(car_request_direction(719, 0, 720, -1) == 1);
static_assert(car_request_direction(0, 719, 720, 1) == -1);
static_assert(car_request_direction(42, 42, 720, -1) == -1);
static_assert(car_request_direction(UINT32_MAX, 0, 720, 1) == 1);
static_assert(car_cache_admit(2 * 1024 * 1024));
static_assert(!car_cache_admit(2 * 1024 * 1024 - 1));
static_assert(car_prefetch_admit(3 * 1024 * 1024, 329728));
static_assert(!car_prefetch_admit(2 * 1024 * 1024 + 329727, 329728));
static_assert(!car_prefetch_admit(0, 329728));
