#pragma once

#include <atomic>
#include <cstdio>
#include <cstdint>
#include <vector>
#include <string>
#include "esp_err.h"
#include "storage_service.h"

// SD-only reader. Installation validates the complete payload; normal playback
// checks metadata and each requested JPEG so opening a 38 MB pack stays quick.
class CarPack {
public:
    // QOI companions can be larger than their JPEG source. Read them in
    // bounded frames and keep enough pack room for 720 high-detail views.
    static constexpr uint32_t QOI_MAX_PACK_BYTES = 96u * 1024u * 1024u;
    static constexpr uint32_t QOI_MAX_FRAME_BYTES = 256u * 1024u;
    explicit CarPack(const char *directory = "/sdcard/cars") : _directory(directory) {}
    ~CarPack() { close(); }
    static std::atomic<bool> installing;
    esp_err_t open(const std::atomic<bool> &cancel,
                   const char *path = nullptr, bool verify_payload = false);
    esp_err_t readFrame(uint32_t index, uint8_t *buffer, size_t capacity, size_t &length);
    esp_err_t openPreferred(const std::atomic<bool> &cancel);
    bool qoi() const { return _qoi; }
    uint32_t sourceCrc() const { return _source_crc; }
    uint32_t originCrc() const { return _origin_crc; }
    void close();
    uint32_t count() const { return _count; }
    uint32_t width() const { return _width; }
    uint32_t height() const { return _height; }
    uint32_t frameBytes(uint32_t index) const { return index < _entries.size() ? _entries[index].size : 0; }
private:
    std::string _directory;
    struct Entry { uint32_t offset, size, crc, index; };
    esp_err_t read(uint32_t offset, void *buffer, size_t length);
    FILE *_file = nullptr;
    uint8_t *_read_buffer = nullptr;
    size_t _read_buffer_bytes = 0;
    uint32_t _seek_us = 0, _io_us = 0, _copy_us = 0, _io_calls = 0;
    uint32_t _sector_size = 0, _file_position = UINT32_MAX;
    storage_service_lease_t _lease = {};
    std::vector<Entry> _entries;
    uint32_t _capacity = 0, _count = 0, _width = 0, _height = 0;
    bool _qoi = false;
    uint32_t _source_crc = 0, _origin_crc = 0;
};
