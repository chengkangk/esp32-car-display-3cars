#pragma once
#include <cstdint>
#include <cstddef>
#include <cstring>
#include "CarDirtyRegion.hpp"
// Bounded streaming decoder for the official QOI format. RGB output goes
// directly to RGB565; transparent inputs are rejected for this opaque viewer.
template<bool Compare>
inline bool car_qoi565_decode(const uint8_t *p, size_t size, uint16_t *out, unsigned w, unsigned h,
                             const uint16_t *base, CarDirtyBands *bands) {
    auto be = [](const uint8_t *b) { return uint32_t(b[0]) << 24 | uint32_t(b[1]) << 16 | uint32_t(b[2]) << 8 | b[3]; };
    const uint8_t end[8] = {0,0,0,0,0,0,0,1};
    if (!p || !out || size < 22 || std::memcmp(p, "qoif", 4) || be(p+4) != w || be(p+8) != h ||
        !w || !h || w > 448 || h > 368 || (p[12] != 3 && p[12] != 4) || p[13] > 1 ||
        std::memcmp(p + size - 8, end, 8)) return false;
    struct Pixel { uint8_t r, g, b, a; };
    Pixel index[64] = {}, px{0,0,0,255};
    uint16_t indexed565[64] = {};
    size_t pos = 14;
    uint16_t color = 0;
    unsigned i = 0;
    unsigned x = 0, y = 0;
    int first = w, last = -1;
    auto emit = [&](uint16_t value) {
        out[i] = value;
        if constexpr (Compare) {
            if (base[i] != value) { if (first == int(w)) first = x; last = x; }
            if (++x == w) { bands->add(y++, first, last); x = 0; first = w; last = -1; }
        }
        ++i;
    };
    while (i < w*h) {
            if (pos >= size - 8) return false;
            uint8_t op = p[pos++];
            // A run repeats one RGB565 value. Convert once and fill sequentially
            // instead of converting/checking the same background pixel 62 times.
            if(op >= 192 && op < 254) {
                unsigned n=(op&63)+1;
                if(n>w*h-i || px.a!=255)return false;
                index[(px.r*3+px.g*5+px.b*7+px.a*11)&63]=px;
                while(n--)emit(color);
                continue;
            }
            if (op < 64) {
                px = index[op];
                if (px.a != 255) return false;
                color = indexed565[op]; emit(color); continue;
            }
            if (op == 254 || op == 255) {
                unsigned n = op == 254 ? 3 : 4;
                if (pos + n > size - 8) return false;
                px.r=p[pos++]; px.g=p[pos++]; px.b=p[pos++];
                if (n == 4) px.a=p[pos++];
            } else switch (op >> 6) {
                case 0: px=index[op & 63]; break;
                case 1: px.r += ((op >> 4)&3)-2; px.g += ((op >> 2)&3)-2; px.b += (op&3)-2; break;
                case 2: {
                    if (pos >= size - 8) return false;
                    uint8_t v=p[pos++]; int dg=(op&63)-32;
                    px.r += dg+(v>>4)-8; px.g += dg; px.b += dg+(v&15)-8; break;
                }
                case 3: return false;
            }
        if (px.a != 255) return false;
        color = uint16_t((px.r >> 3) << 11 | (px.g >> 2) << 5 | (px.b >> 3));
        const unsigned hash = (px.r*3+px.g*5+px.b*7+px.a*11)&63;
        index[hash] = px; indexed565[hash] = color;
        emit(color);
    }
    return pos == size - 8;
}
inline bool car_qoi565(const uint8_t *p, size_t size, uint16_t *out, unsigned w, unsigned h) {
    return car_qoi565_decode<false>(p, size, out, w, h, nullptr, nullptr);
}
inline bool car_qoi565_diff(const uint8_t *p, size_t size, uint16_t *out, unsigned w, unsigned h,
                          const uint16_t *base, CarDirtyBands &bands) {
    return base && car_qoi565_decode<true>(p, size, out, w, h, base, &bands);
}
