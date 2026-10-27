// Compile/run with a host C++17 compiler, -pthread where needed, and
// -Itools/test_stubs/s3_read_pipeline. Uses the production pipeline unchanged.
#include "test_s3_pipeline_fixture.hpp"
using namespace car_pipeline_test;

namespace {
void queued_retarget() {
    Fixture f;
    f.target.store(100); f.shown.store(90);
    require(f.pipeline->offer(100, 1), "Initial read rejected");
    f.disk.waitReads(1); // 100 is in flight and owns its input buffer.
    require(f.pipeline->offer(101, 1), "Neighbor could not queue");
    f.target.store(110); f.pipeline->offerTouch(110, 1);
    f.disk.release(); f.accept(f.take(), 100); // Useful progress, not starvation.
    f.disk.release(true); f.accept(f.take(), 110);
    require(f.disk.reads == std::vector<uint32_t>({100, 110}), "Obsolete queued neighbor was read");
}
void reversal_and_settle() {
    Fixture f;
    f.pipeline->offer(105, 1); f.disk.waitReads(1);
    f.direction.store(-1); f.target.store(98);
    f.disk.release(true); f.accept(f.take(), 98);
    require(f.disk.reads == std::vector<uint32_t>({105, 98}), "Reversal did not follow latest demand");
}
void futures_leave_demand_slot() {
    Fixture f;
    f.target.store(104); f.disk.release(true);
    f.pipeline->offer(105, 1); f.pipeline->offer(106, 1);
    f.disk.waitReads(2);
    f.accept(f.take(), 104);
    f.target.store(105); f.accept(f.take(), 105);
    require(std::count(f.disk.reads.begin(), f.disk.reads.end(), 105u) == 1,
        "A useful future input was read twice");
}
void epoch_and_stop() {
    Fixture f;
    f.epoch.store(2); require(f.take() == nullptr, "Old epoch was accepted");
    f.epoch.store(1); f.stop.store(true); require(f.take() == nullptr, "Stopped demand was accepted");
    require(f.disk.reads.empty(), "Cancelled demand started a read");
}
void serial_fallback() {
    Fixture f(false);
    f.target.store(719); f.direction.store(-1); f.disk.release(true);
    f.accept(f.take(), 719);
}
void diagnostic_and_motion() {
    Fixture f;
    f.disk.release(true);
    auto *s = f.pipeline->take(123, 1, f.stop);
    f.accept(s, 123);
    f.shown.store(100); f.target.store(98);
    std::atomic<int32_t> rate{40000};
    f.pipeline->offer(99, 1);
    s = f.pipeline->takeMotion(99, 1, 720, f.shown, f.target, rate, f.epoch, f.stop);
    f.accept(s, 99);
}
}

int main() {
    try {
        queued_retarget(); reversal_and_settle(); futures_leave_demand_slot();
        epoch_and_stop(); serial_fallback(); diagnostic_and_motion();
        std::cout << "PASS: queued retarget, live-buffer ownership, reversal, final target, "
                     "future reuse, epoch/cancel, serial fallback, exact and Motion reads\n";
    } catch (const std::exception &error) {
        std::cerr << "FAIL: " << error.what() << '\n'; return 1;
    }
}
