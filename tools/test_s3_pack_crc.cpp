// Compile with production CarPack.cpp and the s3_pack / s3_read_pipeline stubs.
#include "../components/CarDisplay/CarPack.hpp"
#include "esp_rom_crc.h"
#include <cstring>
#include <algorithm>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <cstdio>

static void require(bool ok, const char *message) { if (!ok) throw std::runtime_error(message); }
static uint32_t reference(const uint8_t *p, size_t n) {
    uint32_t crc = 0xffffffff;
    while (n--) {
        crc ^= *p++;
        for (int bit = 0; bit < 8; ++bit) crc = (crc >> 1) ^ (0xedb88320u & (0u - (crc & 1u)));
    }
    return ~crc;
}
static void word(std::vector<uint8_t> &b, size_t at, uint32_t value) { std::memcpy(b.data()+at, &value, 4); }
static const char *path = "crc-fixture.carpack"; // Run only inside this task's artifact directory.
static std::vector<uint8_t> fixture(size_t payload, uint32_t offset) {
    std::vector<uint8_t> bytes(offset + payload, 0x6d);
    std::fill(bytes.begin(), bytes.begin()+80, 0);
    std::memcpy(bytes.data(), "CARPK01", 7);
    word(bytes, 8, 1); word(bytes, 12, 1); word(bytes, 16, 448); word(bytes, 20, 368);
    word(bytes, 24, static_cast<uint32_t>(bytes.size()));
    for (size_t i = 0; i < payload; ++i) bytes[offset+i] = uint8_t((i*73) ^ (i>>3));
    word(bytes, 64, offset); word(bytes, 68, static_cast<uint32_t>(payload));
    word(bytes, 72, reference(bytes.data()+offset, payload)); word(bytes, 76, 0);
    word(bytes, 28, reference(bytes.data()+64, 16));
    word(bytes, 32, reference(bytes.data()+80, bytes.size()-80));
    word(bytes, 36, reference(bytes.data(), 64));
    return bytes;
}
static void write(const std::vector<uint8_t> &bytes) {
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    out.write(reinterpret_cast<const char *>(bytes.data()), bytes.size());
    require(bool(out), "Fixture write failed");
}
static unsigned storage_errors = 0;
extern "C" void car_perf_storage(uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, bool ok) {
    if (!ok) ++storage_errors;
}
static void exercise(size_t payload, uint32_t offset, bool staging, size_t dma, bool corrupt) {
    test_no_staging = !staging; test_dma_largest = dma;
    auto bytes = fixture(payload, offset);
    if (corrupt) bytes[offset + payload/2] ^= 0x80; // metadata remains valid
    write(bytes);
    CarPack pack; std::atomic<bool> cancel{false};
    require(pack.open(cancel, path) == ESP_OK, "Production open failed");
    std::vector<uint8_t> output(payload + 16, 0xa5);
    test_crc_calls = 0; test_crc_bytes = 0; test_crc_all_staging = true;
    test_check_crc_source = true;
    size_t length = 0;
    const auto result = pack.readFrame(0, output.data(), payload, length);
    test_check_crc_source = false;
    require(result == (corrupt ? ESP_ERR_INVALID_CRC : ESP_OK), "CRC accepted damage or rejected valid frame");
    require(length == (corrupt ? 0 : payload), "Invalid length on success/failure");
    require(test_crc_bytes == payload, "Padding was included or payload bytes omitted/repeated");
    require(test_crc_calls > 0 && (staging ? test_crc_all_staging : !test_crc_all_staging),
            "CRC read PSRAM destination despite available internal staging");
    require(std::memcmp(output.data(), bytes.data()+offset, payload) == 0, "Output changed");
    for (size_t i = payload; i < output.size(); ++i) require(output[i] == 0xa5, "Output bounds exceeded");
    require(pack.readFrame(1, output.data(), payload, length) == ESP_ERR_INVALID_ARG, "Bad index accepted");
    require(pack.readFrame(0, output.data(), payload-1, length) == ESP_ERR_INVALID_SIZE, "Small output accepted");
    pack.close(); require(test_allocations.empty(), "Staging allocation leaked");
}
int main() {
    try {
        for (size_t dma : {size_t(38912), size_t(65536)})
            for (uint32_t offset : {80u, 511u, 512u, 513u})
                for (size_t size : {size_t(4), size_t(8191), size_t(8192), size_t(16385), size_t(60001)})
                    exercise(size, offset, true, dma, false);
        exercise(60001, 513, true, 38912, true);
        exercise(60001, 513, false, 65536, false);
        exercise(60001, 513, false, 65536, true);
        require(storage_errors == 2, "Corruption errors were not reported");
        std::remove(path);
        std::cout << "PASS: production CarPack CRC, 8/16 KiB staging, unaligned/EOF, direct fallback, corruption, bounds\n";
    } catch (const std::exception &e) { test_check_crc_source = false; std::cerr << "FAIL: " << e.what() << '\n'; return 1; }
}
