#pragma once
#include <cstdlib>
#include <cstdint>
#include <vector>
constexpr unsigned MALLOC_CAP_DMA = 1, MALLOC_CAP_INTERNAL = 2;
inline bool test_no_staging = false;
inline size_t test_dma_largest = 65536;
struct TestAllocation { uintptr_t address; size_t size; };
inline std::vector<TestAllocation> test_allocations;
inline size_t heap_caps_get_largest_free_block(unsigned) { return test_dma_largest; }
inline void *heap_caps_aligned_alloc(size_t, size_t size, unsigned) {
    if (test_no_staging) return nullptr;
    void *p = std::malloc(size);
    if (p) test_allocations.push_back({reinterpret_cast<uintptr_t>(p), size});
    return p;
}
inline void heap_caps_free(void *p) {
    const auto address = reinterpret_cast<uintptr_t>(p);
    for (size_t i = 0; i < test_allocations.size(); ++i) if (test_allocations[i].address == address) {
        test_allocations.erase(test_allocations.begin() + i); break;
    }
    std::free(p);
}
inline bool test_is_staging(const void *p, size_t size) {
    const auto address = reinterpret_cast<uintptr_t>(p);
    for (auto a : test_allocations)
        if (address >= a.address && address - a.address <= a.size && size <= a.size - (address - a.address)) return true;
    return false;
}
