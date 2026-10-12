#pragma once
#include <cstddef>
#include <cstdint>

struct CarReadPlan { uint32_t start; size_t skip, read_bytes, copy_bytes; };

// Read sector-aligned spans, except for the bounded final span at file EOF.
// JPEG boundaries remain untouched; only the requested bytes reach the caller.
constexpr CarReadPlan car_read_plan(uint32_t offset, size_t length, uint32_t total,
                                   uint32_t sector, size_t capacity)
{
    if (!sector || capacity < sector || capacity % sector || offset > total ||
        length > total - offset || !length) return {};
    const uint32_t start = offset - offset % sector;
    const size_t skip = offset - start;
    const size_t copy = length < capacity - skip ? length : capacity - skip;
    const size_t aligned = ((skip + copy + sector - 1) / sector) * sector;
    const size_t available = total - start;
    return {start, skip, aligned < available ? aligned : available, copy};
}
