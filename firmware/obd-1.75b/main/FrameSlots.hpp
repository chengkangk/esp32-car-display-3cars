#pragma once
#include <cstdint>

// Call under the publication lock. The decoder can only claim Free/Ready
// buffers, never an image still owned by either LVGL image object.
class FrameSlots {
public:
    enum class State { Free, Decoding, Ready, Showing };
    struct Slot { State state = State::Free; unsigned key = 0; bool dashboard = false; uint64_t sequence = 0; };
    static constexpr unsigned count = 4;
    Slot slots[count];
    int claim(unsigned key, bool dashboard, uint64_t sequence) {
        int chosen = -1;
        for (unsigned i = 0; i < count; ++i) {
            if (slots[i].state == State::Free) { chosen = i; break; }
            if (slots[i].state == State::Ready && (chosen < 0 || slots[i].sequence < slots[chosen].sequence)) chosen = i;
        }
        if (chosen >= 0) slots[chosen] = {State::Decoding, key, dashboard, sequence};
        return chosen;
    }
    bool publish(unsigned slot) {
        if (slot >= count || slots[slot].state != State::Decoding) return false;
        slots[slot].state = State::Ready;
        return true;
    }
    int take(bool dashboard, uint64_t after) {
        int chosen = -1;
        for (unsigned i = 0; i < count; ++i)
            if (slots[i].state == State::Ready && slots[i].dashboard == dashboard && slots[i].sequence > after &&
                (chosen < 0 || slots[i].sequence > slots[chosen].sequence)) chosen = i;
        if (chosen >= 0) slots[chosen].state = State::Showing;
        return chosen;
    }
    bool release(unsigned slot) {
        if (slot >= count || slots[slot].state != State::Showing) return false;
        slots[slot].state = State::Free;
        return true;
    }
    void discard(unsigned slot) { if (slot < count && slots[slot].state == State::Decoding) slots[slot].state = State::Free; }
};
