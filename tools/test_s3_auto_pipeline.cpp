// Exercise the production exact-input path used by deadline-driven Auto.
#include "test_s3_pipeline_fixture.hpp"
#include "../components/CarDisplay/CarAutoSchedule.hpp"
using namespace car_pipeline_test;

void scheduled_inputs_overlap_without_rereading() {
    for (int direction : {-1, 1}) {
        Fixture f;
        f.rate.store(direction < 0 ? 53333 : -53333);
        f.disk.release(true);
        // The live target deliberately lags the scheduled future view.
        f.target.store(719);
        const uint32_t first = car_auto_view(719, 0xfffffff0U, 48, 720, direction);
        const uint32_t second = car_auto_view(719, 0xfffffff0U, 112, 720, direction);
        auto *slot = f.pipeline->take(first, 1, f.stop, &f.epoch, &f.rate, f.rate.load());
        require(slot && slot->index == first, "Auto followed live demand instead of its deadline");
        require(f.pipeline->offer(second, 1), "Next scheduled read could not overlap decode");
        f.disk.waitReads(2); f.waitReady(1);
        require(slot->data[0] == uint8_t(first), "Overlapping input overwrote decoding buffer");
        f.pipeline->release(slot);
        f.accept(f.pipeline->take(second, 1, f.stop, &f.epoch, &f.rate, f.rate.load()), second);
        require(f.disk.reads == std::vector<uint32_t>({first, second}), "Scheduled input was reread");
    }
}

void scheduled_wait_cancels_and_hands_off_to_touch() {
    for (unsigned reason = 0; reason < 4; ++reason) {
        Fixture f;
        auto waiting = std::async(std::launch::async, [&] {
            return f.pipeline->take(97, 1, f.stop, &f.epoch, &f.rate, 40000);
        });
        f.disk.waitReads(1);
        if (reason == 0) f.rate.store(0);
        if (reason == 1) f.rate.store(-40000);
        if (reason == 2) f.epoch.store(2);
        if (reason == 3) f.stop.store(true);
        require(f.finishMotion(waiting) == nullptr, "Cancelled Auto wait retained its consumer");
        f.stop.store(false); f.epoch.store(2); f.target.store(104); f.direction.store(1);
        f.disk.release(true);
        f.accept(f.pipeline->takeTouch(2, 720, f.shown, f.target, f.direction, f.epoch, f.stop), 104);
    }
}

int main() {
    try {
        scheduled_inputs_overlap_without_rereading();
        scheduled_wait_cancels_and_hands_off_to_touch();
        std::cout << "PASS: Auto deadline inputs, overlap ownership, wrap, cancellation and Touch handoff\n";
    } catch (const std::exception &error) {
        std::cerr << "FAIL: " << error.what() << '\n'; return 1;
    }
}
