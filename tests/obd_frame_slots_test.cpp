#include "FrameSlots.hpp"
#include <cstdlib>
#include <iostream>
#define CHECK(x) do { if (!(x)) { std::cerr << __LINE__ << ": " #x "\n"; std::exit(1); } } while (false)
int main() {
    FrameSlots slots;
    int car = slots.claim(0, false, 1); CHECK(car >= 0);
    CHECK(slots.publish(car)); CHECK(slots.take(false, 0) == car);
    int dash = slots.claim(720, true, 2); CHECK(dash >= 0 && dash != car);
    CHECK(slots.publish(dash)); CHECK(slots.take(true, 0) == dash);
    int older = slots.claim(1, false, 3); CHECK(older != car && older != dash);
    CHECK(slots.publish(older));
    int newest = slots.claim(2, false, 4); CHECK(newest != car && newest != dash && newest != older);
    CHECK(slots.publish(newest));
    CHECK(slots.take(false, 1) == newest); // Newest complete frame wins.
    CHECK(slots.take(true, 2) == -1); // Never publish a car into the RPM image.
    int replacement = slots.claim(3, false, 5);
    CHECK(replacement == older); // Only stale Ready can be reclaimed.
    CHECK(slots.claim(4, false, 6) == -1); // Three GUI-owned + one decoder-owned.
    CHECK(!slots.release(replacement)); CHECK(!slots.publish(car));
    CHECK(slots.release(car));
    CHECK(slots.claim(5, false, 6) == car);
    slots.discard(car); CHECK(slots.slots[car].state == FrameSlots::State::Free);
    CHECK(slots.publish(replacement)); CHECK(slots.take(false, 5) == -1);
    CHECK(slots.take(false, 4) == replacement);
    std::cout << "Frame ownership/latest publication: passed\n";
}
