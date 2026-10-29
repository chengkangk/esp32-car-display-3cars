#include "../components/CarDisplay/CarAutoReady.hpp"
#include <iostream>
#include <stdexcept>

static void require(bool value, const char *message) {
    if (!value) throw std::runtime_error(message);
}
constexpr bool phase() {
    for (int dir : {-1, 1}) for (uint32_t start = 0; start < 720; ++start) {
        if (car_auto_view(start, 0, 720, dir) != start ||
            car_auto_view(start, 13500, 720, dir) != start) return false;
        if (car_auto_view(start, 40, 720, dir) != car_neighbor(start, dir * 2, 720)) return false;
        // Rational angular phase is anchored, not accumulated rounded steps.
        if (car_auto_view(start, 1000, 720, dir) != car_neighbor(start, dir * 53, 720)) return false;
        if (car_auto_view(start, 13540, 720, dir) != car_auto_view(start, 40, 720, dir)) return false;
    }
    return car_auto_view(0, 40, 0, 1) == 0;
}
static_assert(phase(), "Absolute phase must retain 13.5 s target without rounding drift");
static_assert(car_auto_due(0, 0xfffffff0u) && !car_auto_due(0xfffffff0u, 0), "Tick wrap");
constexpr uint64_t long_run = uint64_t(1) << 32;
static_assert(car_auto_view(300, long_run + 13500, 720, 1) ==
              car_auto_view(300, long_run, 720, 1), "Angular phase survives full tick rollover");
static_assert(car_auto_catch_up(141, 0, 40) == 160 && car_auto_catch_up(79, 0, 40) == 40,
              "Only skip unstarted work after a whole sample interval");
static_assert(car_auto_catch_up(101, 0, long_run + 40) == long_run + 120,
              "Late-work catch-up retains the full logical time across tick wrap");
static_assert(car_auto_choose_input(141,0,40,true,true).offset == 40 &&
              car_auto_choose_input(141,0,40,true,true).reused, "Keep useful started work");
static_assert(car_auto_choose_input(141,0,40,false,true).offset == 160 &&
              car_auto_choose_input(141,0,40,true,false).discarded, "Skip unstarted/obsolete work");
static_assert(!car_auto_offer_next(80,40) && car_auto_offer_next(79,40),
              "Late preparation must stop feeding obsolete predictions");
static_assert(car_auto_choose_input(141,0,40,false,true).skipped == 3,
              "Catch up after a reused late input without unbounded latency");

int main() {
    try {
        CarAutoReady<unsigned> ready;
        // Producer fills three COMPLETE frames before the first deadline.
        const uint32_t origin = 0xffffffb0u;
        require(ready.push(1, origin + 40) && ready.push(2, origin + 80) &&
                ready.push(3, origin + 120) && !ready.push(4, origin + 160), "Bound failed");
        require(ready.back() == 3 && ready.popDue(origin + 39).value == 0, "Future frame leaked");
        require(ready.popDue(origin + 40).value == 1, "First deadline");
        // A 60 ms storage wobble can be covered by already prepared frames.
        require(ready.popDue(origin + 80).value == 2 && ready.popDue(origin + 120).value == 3,
                "Prepared frames were lost during producer stall");
        require(ready.size() == 0 && ready.pop().value == 0, "Empty state");
        require(ready.push(4, 160) && ready.push(5, 200) && ready.push(6, 240), "Ring reuse");
        unsigned newest = 0, skipped = 0;
        for (;;) {
            auto item = ready.popDue(215);
            if (!item.value) break;
            if (newest) ++skipped;
            newest = item.value;
        }
        require(newest == 5 && skipped == 1 && ready.size() == 1 && ready.back() == 6,
                "Late consumer must preserve future frames and avoid catch-up bursts");
        // Epoch/Touch handoff drains every owned pointer; old-direction frames
        // must never remain behind the newly seeded direction.
        require(ready.pop().value == 6 && ready.size() == 0, "Reset did not drain");
        require(ready.push(7, 0) && ready.popDue(0).value == 7, "Zero deadline at tick wrap");
        std::cout << "PASS: bounded complete-frame FIFO, preroll, deadlines, stalled producer, late GUI, reset, wrap\n";
    } catch (const std::exception &error) { std::cerr << "FAIL: " << error.what() << '\n'; return 1; }
}
