#pragma once
#include "CarPerf.h"

// Stored in PSRAM by the owner. No I/O, allocation or clock calls here.
class CarAutoProfile {
public:
    struct Row {
        uint32_t tick = 0, view = 0, gap_max = 0;
        unsigned min_depth = 3, max_depth = 0;
        car_perf_stats_t totals{};
    };
    static constexpr unsigned capacity = 31; // baseline + 30 real intervals
    Row rows[capacity]{};
    unsigned count = 0, min_depth = 3, max_depth = 0;
    uint32_t epoch = 0;
    bool qoi = false, active = false, complete = false;
    int direction = 0;
    void begin(uint32_t tick, uint32_t generation, bool format, uint32_t view,
               int dir, const car_perf_stats_t &totals) {
        count = 1; epoch = generation; qoi = format; direction = dir;
        active = true; complete = false; min_depth = 3; max_depth = 0;
        rows[0] = {tick, view, 0, 3, 0, totals};
    }
    bool observe(uint32_t tick, uint32_t generation, bool format, uint32_t view,
                 unsigned depth, bool valid, const car_perf_stats_t &totals, uint32_t gap_max) {
        if (!active) return false;
        if (depth < min_depth) min_depth = depth;
        if (depth > max_depth) max_depth = depth;
        const bool cancelled = !valid || generation != epoch || format != qoi;
        if (!cancelled && tick - rows[count-1].tick < 1000) return false;
        if (count < capacity) rows[count++] = {tick, view, gap_max, min_depth, max_depth, totals};
        min_depth = 3; max_depth = 0;
        complete = !cancelled && tick - rows[0].tick >= 30000;
        active = !cancelled && !complete && count < capacity;
        return true;
    }
};
