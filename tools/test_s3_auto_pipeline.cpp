// Auto targets use the production Touch reader, including in-flight reuse.
#include "test_s3_pipeline_fixture.hpp"
#include "../components/CarDisplay/CarAutoSchedule.hpp"
#include "../components/CarDisplay/CarViewControl.hpp"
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
int main() {
    try {
        for (int direction : {-1, 1}) for (bool async : {false, true}) continuous_auto(direction, async);
        in_flight_progress(); cancelled_handoff();
        std::cout << "PASS: shared Auto/Touch inputs, wrap, reversal, serial fallback, progress, epoch handoff\n";
    } catch (const std::exception &error) {
        std::cerr << "FAIL: " << error.what() << '\n'; return 1;
    }
}
