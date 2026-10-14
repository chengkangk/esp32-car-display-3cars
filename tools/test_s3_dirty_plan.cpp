#include "../components/CarDisplay/CarDirtyRegion.hpp"
constexpr bool coverage() {
    CarDirtyBands bands;
    for (int y = 0; y < 368; ++y) {
        const int first = (y * 37) % 200, last = 447 - (y * 19) % 200;
        bands.add(y, first, last);
    }
    const auto plan = bands.finish();
    if (!plan.count || plan.count > 8 || plan.bounds.y1 != 0 || plan.bounds.y2 != 367) return false;
    for (int y = 0; y < 368; ++y) for (int x = (y * 37) % 200; x <= 447 - (y * 19) % 200; ++x) {
        bool covered = false;
        for (unsigned i = 0; i < plan.count; ++i) {
            const auto &r = plan.regions[i];
            if (x >= r.x1 && x <= r.x2 && y >= r.y1 && y <= r.y2) covered = true;
        }
        if (!covered) return false;
    }
    return true;
}
constexpr bool sparse() {
    CarDirtyBands empty;
    if (empty.finish().count) return false;
    empty.add(1, 3, 2); empty.add(-1, 0, 1); empty.add(368, 0, 1);
    if (empty.finish().count) return false;
    empty.add(0, 0, 0); empty.add(367, 447, 447);
    const auto plan = empty.finish();
    return plan.count == 2 && car_dirty_area(plan.bounds) == 448 * 368 &&
           car_dirty_area(plan.regions[0]) + car_dirty_area(plan.regions[1]) == 2;
}
static_assert(coverage(), "Bounded plan covers every changed row extent, including all band boundaries");
static_assert(sparse(), "Empty/invalid extents and distant corner changes");
