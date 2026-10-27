// Host C++17; -pthread -Itools/test_stubs/s3_read_pipeline.
#include "test_s3_pipeline_fixture.hpp"
#include "../components/CarDisplay/CarMotionTiming.hpp"
using namespace car_pipeline_test;

namespace {
void reversal_cancels_queued_work() {
    Fixture f;
    f.target.store(98);
    f.pipeline->offer(99, 1); f.disk.waitReads(1);
    f.pipeline->offer(97, 1); // Future read waits behind in-flight 99.
    const unsigned waits = test_blocking_queue_waits.load();
    auto pending = f.startMotion(99); f.waitConsumer(waits);
    f.rate.store(-40000); f.target.store(102);
    require(f.finishMotion(pending) == nullptr, "Reversal did not cancel the old Motion wait");
    f.disk.release(true); f.accept(f.takeMotion(102), 102);
    require(f.disk.reads == std::vector<uint32_t>({99, 102}), "Old-direction queued read survived reversal");
}
void neutral_epoch_and_stop() {
    for (unsigned reason = 0; reason < 3; ++reason) {
        Fixture f;
        f.target.store(98);
        f.pipeline->offer(99, 1); f.disk.waitReads(1);
        f.pipeline->offer(97, 1);
        const unsigned waits = test_blocking_queue_waits.load();
        auto pending = f.startMotion(99); f.waitConsumer(waits);
        if (reason == 0) { f.rate.store(0); f.target.store(100); }
        else if (reason == 1) f.epoch.store(2);
        else f.stop.store(true);
        require(f.finishMotion(pending) == nullptr, "Neutral/epoch/stop did not cancel Motion wait");
        require(f.disk.reads == std::vector<uint32_t>({99}), "Cancelled queued frame was read");
        // Switch to Touch while the prior read still owns its buffer.
        f.epoch.store(1); f.stop.store(false); f.target.store(103);
        f.disk.release(true); f.accept(f.take(), 103);
        require(f.disk.reads == std::vector<uint32_t>({99, 103}), "Cancelled work leaked into Touch");
    }
}
void future_slots_reserve_current_demand() {
    Fixture f;
    f.target.store(98); f.disk.release(true);
    f.pipeline->offer(96, 1); f.pipeline->offer(95, 1); f.waitReady(2);
    f.accept(f.takeMotion(98), 98);
    f.target.store(96); f.accept(f.takeMotion(96), 96);
    require(f.disk.reads == std::vector<uint32_t>({96, 95, 98}), "Future slot was reread or demand was not serviced");
}
void newer_ready_drops_lagging_result() {
    Fixture f;
    f.target.store(97); f.disk.release(true);
    f.pipeline->offer(99, 1); f.pipeline->offer(98, 1); f.waitReady(2);
    auto *newer = f.takeMotion(97);
    require(newer && newer->index == 98, "Newest useful ready slot was not selected");
    f.pipeline->release(newer); // Deliberately keep GUI shown=100 until its next tick.
    f.accept(f.takeMotion(97), 97);
    require(f.disk.reads == std::vector<uint32_t>({99, 98, 97}), "Lagging ready slot overwrote forward progress");
}
void useful_prediction_is_preserved() {
    Fixture f;
    f.target.store(98);
    f.pipeline->offer(99, 1); f.disk.waitReads(1);
    f.pipeline->offerMotion(97, 1, 720, 100, 98, 40000);
    f.pipeline->offerMotion(96, 1, 720, 100, 98, 40000); // Do not occupy both slots with predictions.
    f.disk.release(); f.accept(f.takeMotion(99), 99);
    f.target.store(97); f.disk.release(true); f.accept(f.takeMotion(97), 97);
    require(f.disk.reads == std::vector<uint32_t>({99, 97}), "Useful prediction was discarded or a second future was read");
}
void serial_fallback_and_wrap() {
    Fixture serial(false);
    serial.target.store(98); serial.disk.release(true);
    serial.accept(serial.takeMotion(99), 99);
    serial.rate.store(0); require(serial.takeMotion(98) == nullptr, "Neutral serial fallback read old demand");
    serial.rate.store(-40000); serial.target.store(102);
    serial.accept(serial.takeMotion(97), 102); // Retarget invalid old-direction index.
    serial.shown.store(719); serial.target.store(1);
    serial.accept(serial.takeMotion(0), 0);
}
void timed_prediction_waits_for_real_demand() {
    for (int32_t speed : {8000, 80000, 120000}) {
        Fixture f;
        f.rate.store(speed); f.target.store(99);
        const auto prediction = car_motion_predict(99, 720, speed, 40000, 17000);
        f.pipeline->offerMotion(prediction.index, 1, 720, 100, 99, speed);
        f.disk.waitReads(1); f.disk.release(true);
        // A completed predicted angle must not jump ahead of the real controller.
        f.accept(f.takeMotion(99), 99);
        f.target.store(prediction.index); f.accept(f.takeMotion(prediction.index), prediction.index);
        require(f.disk.reads == std::vector<uint32_t>({prediction.index, 99}),
                "Timed future prediction was displayed early, reread, or blocked current demand");
    }
}
void lagging_decode_overlaps_current_demand() {
    for (const int32_t speed : {120000, -120000}) {
        Fixture f;
        const uint32_t current = speed > 0 ? 99 : 101;
        const uint32_t wanted = speed > 0 ? 96 : 104;
        f.rate.store(speed); f.target.store(current);
        f.disk.release(true);
        auto *decoding = f.takeMotion(current);
        require(decoding && decoding->index == current, "Missing current decode slot");
        // A slow stage let new demand arrive while this slot is decoding.
        // Its only free peer must read wanted, not a further predicted angle.
        f.target.store(wanted);
        const auto next = car_motion_next_input(current, wanted, 720, speed, 40000, 17000);
        f.pipeline->offerMotion(next.index, 1, 720, f.shown.load(), wanted, speed);
        f.waitReady(1);
        f.accept(decoding, current);
        f.accept(f.takeMotion(wanted), wanted);
        require(f.disk.reads == std::vector<uint32_t>({current, wanted}),
                "Speculative read delayed demand during a lagging decode");
    }
}
}

int main() {
    try {
        reversal_cancels_queued_work(); neutral_epoch_and_stop();
        future_slots_reserve_current_demand(); newer_ready_drops_lagging_result();
        useful_prediction_is_preserved(); serial_fallback_and_wrap();
        timed_prediction_waits_for_real_demand();
        lagging_decode_overlaps_current_demand();
        std::cout << "PASS: Motion reversal, neutral/epoch/stop, in-flight ownership, Touch handoff, "
                     "future-slot reservation/reuse, newest ready, prediction retention, serial/wrap, timed prediction, demand overlap\n";
    } catch (const std::exception &error) {
        std::cerr << "FAIL: " << error.what() << '\n'; return 1;
    }
}
