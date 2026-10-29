// Shared reader regressions remain useful for Touch and the historical path;
// normal Auto now uses cancellable exact reads for a bounded future-frame FIFO.
#include "test_s3_pipeline_fixture.hpp"
#include "../components/CarDisplay/CarAutoSchedule.hpp"
#include "../components/CarDisplay/CarViewControl.hpp"
#include "../components/CarDisplay/CarAutoReady.hpp"
using namespace car_pipeline_test;

void continuous_auto(int direction, bool asynchronous) {
    Fixture f(asynchronous);
    CarAutoControl control;
    control.reset(0);
    uint32_t selected = direction > 0 ? 1 : 718;
    f.shown.store(selected);
    f.direction.store(-direction);
    f.disk.release(true);
    for (uint32_t now : {32u, 80u, 144u, 192u, 256u}) {
        selected = car_frame_step(selected, control.advance(now, 720, direction), 720);
        f.target.store(selected);
        f.accept(f.take(), selected);
    }
    // Pause, then reverse from the displayed view with a fresh epoch.
    f.epoch.store(2);
    control.reset(100000);
    f.direction.store(direction);
    selected = car_frame_step(f.shown.load(), control.advance(100048, 720, -direction), 720);
    f.target.store(selected);
    f.accept(f.pipeline->takeTouch(2, 720, f.shown, f.target, f.direction, f.epoch, f.stop), selected);
}
void in_flight_progress() {
    Fixture f;
    f.shown.store(100); f.target.store(102);
    f.pipeline->offerTouch(102, 1); f.disk.waitReads(1);
    f.target.store(105); f.pipeline->offerTouch(105, 1);
    f.disk.release(); f.accept(f.take(), 102);
    f.disk.release(true); f.accept(f.take(), 105);
    require(f.disk.reads == std::vector<uint32_t>({102, 105}), "Auto discarded useful progress or reread input");
}
void cancelled_handoff() {
    Fixture f;
    auto waiting = std::async(std::launch::async, [&] { return f.take(); });
    f.disk.waitReads(1); f.epoch.store(2);
    require(f.finishWait(waiting) == nullptr, "Old Auto epoch remained active");
    f.target.store(98); f.direction.store(-1); f.disk.release(true);
    f.accept(f.pipeline->takeTouch(2, 720, f.shown, f.target, f.direction, f.epoch, f.stop), 98);
}
void future_exact_handoff() {
    Fixture f;
    // A speculative/Auto exact wait must release control on a new epoch while
    // the SD task keeps ownership of the old in-flight input.
    auto waiting = std::async(std::launch::async, [&] {
        return f.pipeline->take(108, 1, f.stop, &f.epoch);
    });
    f.disk.waitReads(1); f.epoch.store(2);
    require(f.finishWait(waiting) == nullptr, "Future exact read ignored epoch cancellation");
    f.direction.store(-1); f.target.store(98); f.disk.release(true);
    f.accept(f.pipeline->take(98, 2, f.stop, &f.epoch), 98);
    require(f.disk.reads == std::vector<uint32_t>({108, 98}), "Handoff repeated old I/O or corrupted slot");
}
void prefetch_yields_to_demand() {
    Fixture f;
    std::atomic<uint32_t> requested{UINT32_MAX};
    auto waiting = std::async(std::launch::async, [&] {
        return f.pipeline->take(106, 1, f.stop, &f.epoch, nullptr, 0, &requested);
    });
    f.disk.waitReads(1); requested.store(110);
    require(f.finishWait(waiting) == nullptr, "Prefetch blocked the new demand");
    f.target.store(110); f.disk.release(); f.waitReady(1);
    f.accept(f.take(), 106); // only the useful intermediate has completed
    f.disk.release(true); f.accept(f.take(), 110);
}
void late_started_input_is_reused() {
    Fixture f;
    f.disk.release(true);
    for (int direction : {-1, 1}) {
        const uint32_t index = car_auto_view(100, 40, 720, direction);
        f.pipeline->offer(index, 1); f.waitReady(1);
        require(f.pipeline->hasInput(index, 1) && !f.pipeline->hasInput(index, 2), "Input ownership query");
        const auto skipped = car_auto_catch_up(141, 0, 40);
        require(skipped == 160, "Fixture must be late enough to skip original plan");
        // The producer must finish started work rather than ask exact take for
        // a different index and discard this already-completed SD payload.
        f.accept(f.pipeline->take(index, 1, f.stop, &f.epoch), index);
        require(!f.pipeline->hasInput(index, 1), "Consumed input retained ownership");
    }
    require(f.disk.reads.size() == 2, "Started inputs were reread");
}
int main() {
    try {
        for (int direction : {-1, 1}) for (bool async : {false, true}) continuous_auto(direction, async);
        in_flight_progress(); cancelled_handoff(); future_exact_handoff(); prefetch_yields_to_demand();
        late_started_input_is_reused();
        std::cout << "PASS: input reuse, wrap, reversal, serial fallback, exact-future epoch handoff, prefetch yielding\n";
    } catch (const std::exception &error) {
        std::cerr << "FAIL: " << error.what() << '\n'; return 1;
    }
}
