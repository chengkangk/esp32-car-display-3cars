// Host C++17; exercise the production shared latest-target scheduler.
#include "test_s3_pipeline_fixture.hpp"
using namespace car_pipeline_test;

namespace {
void queued_old_work_is_replaced() {
    Fixture f;
    f.target.store(94);
    f.pipeline->offer(99, 1); f.disk.waitReads(1);
    f.pipeline->offer(98, 1); // Not started; forward but no longer newest demand.
    const unsigned waits = test_blocking_queue_waits.load();
    auto pending = f.startMotionLatest(); f.waitConsumer(waits);
    f.disk.release();
    f.accept(f.finishMotion(pending), 99); // Reuse the immutable in-flight read.
    f.disk.release(true); f.accept(f.takeMotionLatest(), 94);
    require(f.disk.reads == std::vector<uint32_t>({99, 94}), "Queued old Motion read delayed newest demand");
}
void cancellation_and_touch_handoff() {
    for (unsigned reason = 0; reason < 4; ++reason) {
        Fixture f;
        f.target.store(98);
        f.pipeline->offer(99, 1); f.disk.waitReads(1); f.pipeline->offer(97, 1);
        const unsigned waits = test_blocking_queue_waits.load();
        auto pending = f.startMotionLatest(); f.waitConsumer(waits);
        if (reason == 0) f.rate.store(0);
        if (reason == 1) { f.rate.store(-120000); f.target.store(103); }
        if (reason == 2) f.epoch.store(2);
        if (reason == 3) f.stop.store(true);
        require(f.finishMotion(pending) == nullptr, "Latest Motion wait survived stop/sign/epoch cancellation");
        require(f.disk.reads == std::vector<uint32_t>({99}), "Cancellation started queued work");
        f.epoch.store(1); f.stop.store(false); f.target.store(103); f.direction.store(1);
        f.disk.release(true); f.accept(f.take(), 103);
        require(f.disk.reads == std::vector<uint32_t>({99, 103}), "Motion slot ownership leaked into Touch");
    }
}
void future_inputs_do_not_starve_demand() {
    Fixture f;
    f.target.store(98); f.disk.release(true);
    f.pipeline->offer(96, 1); f.pipeline->offer(95, 1); f.waitReady(2);
    f.accept(f.takeMotionLatest(), 98);
    f.target.store(96); f.accept(f.takeMotionLatest(), 96);
    require(f.disk.reads == std::vector<uint32_t>({96, 95, 98}), "Ready future slot was displayed early or reread");
}
void newest_ready_preserves_progress() {
    Fixture f;
    f.target.store(97); f.disk.release(true);
    f.pipeline->offer(99, 1); f.pipeline->offer(98, 1); f.waitReady(2);
    auto *newer = f.takeMotionLatest();
    require(newer && newer->index == 98, "Latest scheduler chose older ready input");
    f.pipeline->release(newer); // GUI deliberately still shown=100.
    f.accept(f.takeMotionLatest(), 97);
    require(f.disk.reads == std::vector<uint32_t>({99, 98, 97}), "Older ready input overwrote pending progress");
}
void equivalent_touch_and_motion_streams() {
    for (int step : {-1, 1}) {
        std::vector<uint32_t> reference;
        for (bool motion : {false, true}) {
            Fixture f;
            f.direction.store(step); f.rate.store(step < 0 ? 120000 : -120000);
            f.shown.store(step < 0 ? 2 : 718); f.disk.release(true);
            for (unsigned tick = 0; tick < 40; ++tick) {
                const uint32_t shown = f.shown.load();
                const auto next = [=](unsigned delta) { return (shown + 720 + step * int(delta)) % 720; };
                f.target.store(next(4));
                f.pipeline->offer(next(1), 1); f.pipeline->offer(next(3), 1); f.waitReady(2);
                f.accept(motion ? f.takeMotionLatest() : f.take(), next(3));
                f.accept(motion ? f.takeMotionLatest() : f.take(), next(4));
            }
            if (!motion) reference = f.disk.reads;
            else require(f.disk.reads == reference, "Identical target streams used different read sequences");
        }
    }
}
void serial_neutral_and_wrap() {
    Fixture f(false);
    f.disk.release(true); f.rate.store(0); f.target.store(98);
    require(f.takeMotionLatest() == nullptr, "Neutral serial Motion read input");
    f.rate.store(120000); f.shown.store(0); f.target.store(719); f.accept(f.takeMotionLatest(), 719);
    f.rate.store(-120000); f.target.store(1); f.accept(f.takeMotionLatest(), 1);
}
void auto_prefetch_wait_cancels_without_losing_slots() {
    for (unsigned reason = 0; reason < 4; ++reason) {
        Fixture f;
        std::atomic<uint32_t> requested{UINT32_MAX};
        const unsigned waits = test_blocking_queue_waits.load();
        auto pending = std::async(std::launch::async, [&] {
            return f.pipeline->take(99, 1, f.stop, &f.epoch, &f.rate, 40000, &requested);
        });
        f.disk.waitReads(1); f.waitConsumer(waits);
        if (reason == 0) f.rate.store(0); // pause
        if (reason == 1) f.rate.store(-40000); // reverse
        if (reason == 2) f.epoch.store(2); // mode/epoch change
        if (reason == 3) requested.store(103); // new live demand takes priority
        require(f.finishMotion(pending) == nullptr, "Auto prefetch wait did not cancel");
        f.rate.store(-40000); f.epoch.store(2); f.target.store(103); f.direction.store(1);
        f.disk.release(true);
        auto *s = f.pipeline->takeTouch(2, 720, f.shown, f.target, f.direction, f.epoch, f.stop);
        f.accept(s, 103);
    }
}
}
int main() {
    try {
        queued_old_work_is_replaced(); cancellation_and_touch_handoff();
        future_inputs_do_not_starve_demand(); newest_ready_preserves_progress();
        equivalent_touch_and_motion_streams(); serial_neutral_and_wrap();
        auto_prefetch_wait_cancels_without_losing_slots();
        std::cout << "PASS: shared latest Motion/Touch stream parity, queued replacement, live ownership, cancellation, future slots and wrap\n";
    } catch (const std::exception &error) { std::cerr << "FAIL: " << error.what() << '\n'; return 1; }
}
