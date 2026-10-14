#pragma once
#include <cstdint>
#include <cstring>
struct CarDirtyRegion {
    int x1 = 0, y1 = 0, x2 = -1, y2 = -1;
    constexpr bool empty() const { return x2 < x1 || y2 < y1; }
};
inline CarDirtyRegion car_dirty_region(const uint16_t *a, const uint16_t *b, int w, int h) {
    CarDirtyRegion r{w, h, -1, -1};
    for (int y = 0; y < h; ++y) {
        const auto *aa = a + y * w, *bb = b + y * w;
        if (!std::memcmp(aa, bb, w * sizeof(uint16_t))) continue;
        int first = 0, last = w - 1;
        while (aa[first] == bb[first]) ++first;
        while (aa[last] == bb[last]) --last;
        if (first < r.x1) r.x1 = first;
        if (last > r.x2) r.x2 = last;
        if (y < r.y1) r.y1 = y;
        r.y2 = y;
    }
    return r;
}

inline constexpr CarDirtyRegion car_dirty_union(CarDirtyRegion a, CarDirtyRegion b) {
    if (a.empty()) return b;
    if (b.empty()) return a;
    return {a.x1 < b.x1 ? a.x1 : b.x1, a.y1 < b.y1 ? a.y1 : b.y1,
            a.x2 > b.x2 ? a.x2 : b.x2, a.y2 > b.y2 ? a.y2 : b.y2};
}
inline constexpr uint32_t car_dirty_area(CarDirtyRegion r) {
    return r.empty() ? 0 : (r.x2 - r.x1 + 1) * (r.y2 - r.y1 + 1);
}
struct CarDirtyPlan {
    CarDirtyRegion bounds;
    CarDirtyRegion regions[8];
    unsigned count = 0;
};
// Exact changed-row extents grouped into 16-row bands. Merge bounded adjacent
// bands by extra pixels, balancing SPI window commands against bus traffic.
class CarDirtyBands {
public:
    constexpr void add(int y, int first, int last) {
        if (first <= last && y >= 0 && y < 368)
            bands_[y / 16] = car_dirty_union(bands_[y / 16], {first, y, last, y});
    }
    constexpr CarDirtyPlan finish() const {
        CarDirtyPlan plan;
        CarDirtyRegion work[23] = {};
        unsigned n = 0;
        for (const auto &band : bands_) if (!band.empty()) {
            work[n++] = band; plan.bounds = car_dirty_union(plan.bounds, band);
        }
        while (n > 1) {
            unsigned best = 0;
            uint32_t cost = UINT32_MAX;
            for (unsigned i = 0; i + 1 < n; ++i) {
                const uint32_t extra = car_dirty_area(car_dirty_union(work[i], work[i+1])) -
                    car_dirty_area(work[i]) - car_dirty_area(work[i+1]);
                if (extra < cost) { cost = extra; best = i; }
            }
            if (n <= 8 && cost > 768) break;
            work[best] = car_dirty_union(work[best], work[best+1]);
            for (unsigned i = best + 1; i + 1 < n; ++i) work[i] = work[i+1];
            --n;
        }
        plan.count = n;
        for (unsigned i = 0; i < n; ++i) plan.regions[i] = work[i];
        return plan;
    }
private:
    CarDirtyRegion bands_[23];
};
inline CarDirtyPlan car_dirty_plan(const uint16_t *a, const uint16_t *b, int w, int h) {
    CarDirtyBands bands;
    if (w <= 0 || h <= 0 || h > 368) return {};
    for (int y = 0; y < h; ++y) {
        const auto *aa = a + y*w, *bb = b + y*w;
        if (!std::memcmp(aa, bb, w * sizeof(uint16_t))) continue;
        int first = 0, last = w - 1;
        while (aa[first] == bb[first]) ++first;
        while (aa[last] == bb[last]) --last;
        bands.add(y, first, last);
    }
    return bands.finish();
}
