#pragma once

#include <atomic>
#include <cstdio>
#include <cstdint>
#include <vector>
#include "esp_err.h"
#include "storage_service.h"

// SD-only reader. Installation validates the complete payload; normal playback
// checks metadata and each requested JPEG so opening a 38 MB pack stays quick.
class CarPack {
public:
    ~CarPack() { close(); }
    static std::atomic<bool> installing;
    esp_err_t open(const std::atomic<bool> &cancel,
                   const char *path = "/sdcard/cars/frames.carpack", bool verify_payload = false);
    esp_err_t readFrame(uint32_t index, uint8_t *buffer, size_t capacity, size_t &length);
    void close();
    uint32_t count() const { return _count; }
    uint32_t width() const { return _width; }
    uint32_t height() const { return _height; }
private:
    struct Entry { uint32_t offset, size, crc, index; };
    esp_err_t read(uint32_t offset, void *buffer, size_t length);
    FILE *_file = nullptr;
    uint8_t *_read_buffer = nullptr;
    uint32_t _sector_size = 0, _file_position = UINT32_MAX;
    storage_service_lease_t _lease = {};
    std::vector<Entry> _entries;
    uint32_t _capacity = 0, _count = 0, _width = 0, _height = 0;
};
