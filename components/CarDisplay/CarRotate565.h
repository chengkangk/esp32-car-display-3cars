#pragma once
#include <stdint.h>
#include <stdbool.h>

#ifdef __cplusplus
#define CAR_ROTATE_INLINE static inline constexpr
#else
#define CAR_ROTATE_INLINE static inline
#endif

// Match LVGL 9.4's 90/270 mappings exactly. Read PSRAM in source-row order;
// strided writes go to internal DMA RAM. Strides are bytes, including padding.
CAR_ROTATE_INLINE void car_rotate565_rows(const uint16_t *src, uint16_t *dst,
    int width, int height, int src_stride, int dst_stride, bool rotate270, bool swap)
{
    src_stride /= 2; dst_stride /= 2;
    const int step = rotate270 ? dst_stride : -dst_stride;
    for (int y = 0; y < height; ++y) {
        const uint16_t *row = src + y * src_stride;
        int position = rotate270 ? height - y - 1 : (width - 1) * dst_stride + y;
        if (swap) {
            for (int x = 0; x < width; ++x, position += step) {
                const uint16_t pixel = row[x];
                dst[position] = (uint16_t)((pixel << 8) | (pixel >> 8));
            }
        } else {
            for (int x = 0; x < width; ++x, position += step) dst[position] = row[x];
        }
    }
}
#undef CAR_ROTATE_INLINE
