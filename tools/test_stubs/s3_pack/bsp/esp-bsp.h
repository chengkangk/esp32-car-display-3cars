#pragma once
#include <cstdint>
struct TestSdCard { struct { uint32_t sector_size = 512; } csd; };
inline TestSdCard test_sd;
inline TestSdCard *bsp_sdcard = &test_sd;
