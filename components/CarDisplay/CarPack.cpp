#include "CarPack.hpp"
#include <cstring>
#include <unistd.h>
#include "esp_rom_crc.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "esp_heap_caps.h"
#include "bsp/esp-bsp.h"
#include "CarReadPlan.hpp"
#include "CarPerf.h"
#include "esp_timer.h"

namespace {
struct Header {
    char magic[8];
    uint32_t version, count, width, height, total, table_crc, payload_crc, header_crc;
    uint8_t reserved[24];
};
static_assert(sizeof(Header) == 64);
constexpr size_t MAX_JPEG_BYTES = 131072; // JPEG frame limit; QOI has a separate bound.
constexpr uint32_t MAX_JPEG_PACK_BYTES = 64 * 1024 * 1024;
constexpr size_t READ_BUFFER_BYTES = 8192;
constexpr size_t LARGE_READ_BUFFER_BYTES = 16384;
// Display scratch is allocated before opening a pack (29,440 bytes today).
// Keep at least 32 KiB contiguous DMA memory after the larger read allocation.
constexpr size_t READ_DMA_RESERVE = 32768;
}

std::atomic<bool> CarPack::installing{false};

void CarPack::close()
{
    if (_file) { fclose(_file); _file = nullptr; }
    heap_caps_free(_read_buffer); _read_buffer = nullptr;
    _read_buffer_bytes = 0;
    _sector_size = 0; _file_position = UINT32_MAX;
    storage_service_release(&_lease);
    std::vector<Entry>().swap(_entries);
    _capacity = _count = _width = _height = 0;
    _qoi = false; _source_crc = _origin_crc = 0;
}

esp_err_t CarPack::read(uint32_t offset, void *buffer, size_t length,
                        uint32_t *frame_crc, uint32_t *crc_us)
{
    if (offset > _capacity || length > _capacity - offset) return ESP_ERR_INVALID_SIZE;
    if (!_file || !buffer) return ESP_ERR_INVALID_ARG;
    auto checksum = [&](const void *bytes, size_t amount) {
        if (!frame_crc) return;
        const int64_t started = esp_timer_get_time();
        *frame_crc = esp_rom_crc32_le(*frame_crc, static_cast<const uint8_t *>(bytes), amount);
        if (crc_us) *crc_us += static_cast<uint32_t>(esp_timer_get_time() - started);
    };
    const int descriptor = fileno(_file);
    auto seek = [&](uint32_t position) {
        if (_file_position == position) return true;
        const int64_t started = esp_timer_get_time();
        const bool ok = ::lseek(descriptor, position, SEEK_SET) >= 0;
        _seek_us += static_cast<uint32_t>(esp_timer_get_time() - started);
        if (!ok) _file_position = UINT32_MAX;
        return ok;
    };
    auto read_bytes = [&](void *target, size_t amount) {
        const int64_t started = esp_timer_get_time();
        const bool ok = ::read(descriptor, target, amount) == static_cast<ssize_t>(amount);
        _io_us += static_cast<uint32_t>(esp_timer_get_time() - started); ++_io_calls;
        if (!ok) _file_position = UINT32_MAX;
        return ok;
    };
    if (!_read_buffer) {
        if (!seek(offset) || !read_bytes(buffer, length)) return ESP_FAIL;
        checksum(buffer, length);
        _file_position = offset + length;
        return ESP_OK;
    }
    auto *destination = static_cast<uint8_t *>(buffer);
    while (length) {
        const auto plan = car_read_plan(offset, length, _capacity, _sector_size, _read_buffer_bytes);
        if (!plan.read_bytes) return ESP_ERR_INVALID_SIZE;
        if (!seek(plan.start) || !read_bytes(_read_buffer, plan.read_bytes)) return ESP_FAIL;
        _file_position = plan.start + plan.read_bytes;
        // Check only this frame's payload, excluding sector padding. Chaining
        // over internal RAM avoids a second full scan of the PSRAM destination.
        checksum(_read_buffer + plan.skip, plan.copy_bytes);
        const int64_t started = esp_timer_get_time();
        memcpy(destination, _read_buffer + plan.skip, plan.copy_bytes);
        _copy_us += static_cast<uint32_t>(esp_timer_get_time() - started);
        destination += plan.copy_bytes; offset += plan.copy_bytes; length -= plan.copy_bytes;
    }
    return ESP_OK;
}

esp_err_t CarPack::open(const std::atomic<bool> &cancel, const char *path, bool verify_payload)
{
    close();
    if (!verify_payload && installing.load()) return ESP_ERR_INVALID_STATE;
    esp_err_t result = storage_service_acquire(&_lease);
    if (result != ESP_OK) return result;
    _file = fopen(path, "rb");
    if (!_file && !verify_payload && !strcmp(path, "/sdcard/cars/frames.carpack")) {
        // Recover the previous validated pack if power failed between the two
        // FAT renames. Do not use an unverified .part file.
        _file = fopen("/sdcard/cars/frames.previous", "rb");
    }
    if (!_file) { close(); return ESP_ERR_NOT_FOUND; }
    // Only seek/tell/close use FILE; payload goes straight through VFS read so
    // stdio never breaks an 8 KiB transfer into smaller prefetch operations.
    setvbuf(_file, nullptr, _IONBF, 0);
    if (fseek(_file, 0, SEEK_END) != 0) { close(); return ESP_FAIL; }
    const long size = ftell(_file);
    if (size < 64 || size > CarPack::QOI_MAX_PACK_BYTES) { close(); return ESP_ERR_INVALID_SIZE; }
    _capacity = static_cast<uint32_t>(size);
    _sector_size = bsp_sdcard ? bsp_sdcard->csd.sector_size : 0;
    const size_t dma_before = heap_caps_get_largest_free_block(MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
    const char *batch_status = "sector_unsupported";
    if (_sector_size && _sector_size <= READ_BUFFER_BYTES && READ_BUFFER_BYTES % _sector_size == 0) {
        // Batch larger frame reads only when a substantial contiguous DMA
        // reserve remains for the display. Low-memory opens keep the old size.
        batch_status = "reserve_limit";
        if (dma_before >= LARGE_READ_BUFFER_BYTES + READ_DMA_RESERVE + 64 &&
            LARGE_READ_BUFFER_BYTES % _sector_size == 0) {
            batch_status = "allocation_failed";
            _read_buffer = static_cast<uint8_t *>(heap_caps_aligned_alloc(
                64, LARGE_READ_BUFFER_BYTES, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL));
            if (_read_buffer) {
                if (heap_caps_get_largest_free_block(MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL) >= READ_DMA_RESERVE) {
                    _read_buffer_bytes = LARGE_READ_BUFFER_BYTES;
                    batch_status = "enabled";
                } else {
                    heap_caps_free(_read_buffer); _read_buffer = nullptr;
                    batch_status = "post_allocation_reserve";
                }
            }
        }
        if (!_read_buffer) {
            _read_buffer = static_cast<uint8_t *>(heap_caps_aligned_alloc(
                64, READ_BUFFER_BYTES, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL));
            if (_read_buffer) _read_buffer_bytes = READ_BUFFER_BYTES;
        }
    }
    ESP_LOGI("car_pack", "Read batch: status=%s dma_before=%u dma_after=%u reserve=%u",
             batch_status, static_cast<unsigned>(dma_before),
             static_cast<unsigned>(heap_caps_get_largest_free_block(MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL)),
             static_cast<unsigned>(READ_DMA_RESERVE));
    ESP_LOGI("car_pack", "Reader: sector=%lu staging=%u fastseek_config=%d",
             static_cast<unsigned long>(_sector_size), static_cast<unsigned>(_read_buffer_bytes),
#ifdef CONFIG_FATFS_USE_FASTSEEK
             1
#else
             0
#endif
    );
    Header header = {};
    result = read(0, &header, sizeof(header));
    if (result != ESP_OK) { close(); return result; }
    const uint32_t header_crc = header.header_crc;
    header.header_crc = 0;
    const bool qoi = !memcmp(header.magic, "CARPK02\0", 8) && header.version == 2;
    if ((!qoi && (memcmp(header.magic, "CARPK01\0", 8) || header.version != 1)) ||
        esp_rom_crc32_le(0, reinterpret_cast<const uint8_t *>(&header), sizeof(header)) != header_crc ||
        !header.count || header.count > 4096 || !header.width || !header.height ||
        header.width > 448 || header.height > 368) {
        close(); return ESP_ERR_INVALID_ARG;
    }
    const uint32_t table_bytes = header.count * sizeof(Entry);
    const uint32_t payload_start = sizeof(header) + table_bytes;
    const uint32_t max_pack_bytes = qoi ? CarPack::QOI_MAX_PACK_BYTES : MAX_JPEG_PACK_BYTES;
    if (header.total > _capacity || header.total > max_pack_bytes || payload_start > header.total ||
        header.total != _capacity) { close(); return ESP_ERR_INVALID_SIZE; }
    _entries.resize(header.count);
    result = read(sizeof(header), _entries.data(), table_bytes);
    if (result != ESP_OK) { close(); return result; }
    if (esp_rom_crc32_le(0, reinterpret_cast<const uint8_t *>(_entries.data()), table_bytes) !=
        header.table_crc) { close(); return ESP_ERR_INVALID_CRC; }
    uint32_t previous_end = payload_start;
    for (uint32_t i = 0; i < header.count; ++i) {
        const Entry &entry = _entries[i];
        if (entry.index != i || entry.offset < previous_end || entry.offset > header.total ||
            entry.size < (qoi ? 22u : 4u) || entry.size > (qoi ? CarPack::QOI_MAX_FRAME_BYTES : MAX_JPEG_BYTES) ||
            entry.size > header.total - entry.offset) {
            close(); return ESP_ERR_INVALID_SIZE;
        }
        previous_end = entry.offset + entry.size;
    }
    // Validate the whole transfer on the worker, with bounded I/O and an exit
    // check between blocks; the LVGL thread never scans megabytes of material.
    uint8_t scratch[4096];
    uint32_t crc = 0;
    for (uint32_t offset = payload_start; verify_payload && offset < header.total;) {
        if (cancel.load()) { close(); return ESP_ERR_INVALID_STATE; }
        size_t amount = header.total - offset;
        if (amount > sizeof(scratch)) amount = sizeof(scratch);
        result = read(offset, scratch, amount);
        if (result != ESP_OK) { close(); return result; }
        crc = esp_rom_crc32_le(crc, scratch, amount);
        offset += amount;
        if ((offset - payload_start) % 65536 == 0) vTaskDelay(1);
    }
    if (verify_payload && crc != header.payload_crc) { close(); return ESP_ERR_INVALID_CRC; }
    _count = header.count; _width = header.width; _height = header.height;
    _qoi = qoi; _source_crc = header_crc;
    if(qoi) memcpy(&_origin_crc, header.reserved, sizeof(_origin_crc));
    ESP_LOGI("car_pack", "SD material: %s; %lu bytes, %lu frames", path,
             static_cast<unsigned long>(_capacity), static_cast<unsigned long>(_count));
    return ESP_OK;
}

esp_err_t CarPack::openPreferred(const std::atomic<bool> &cancel)
{
    esp_err_t result = open(cancel);
    if(result != ESP_OK || qoi()) return result;
    const uint32_t crc=sourceCrc(), n=count(), w=width(), h=height();
    for(const char *path : {"/sdcard/cars/frames.qoipack", "/sdcard/cars/frames.qoi.previous"}) {
        result=open(cancel,path);
        if(result==ESP_OK && qoi() && originCrc()==crc && count()==n && width()==w && height()==h) {
            ESP_LOGI("car_pack","Using RGB565-preserving QOI companion; original JPEG retained");
            return ESP_OK;
        }
    }
    return open(cancel);
}

esp_err_t CarPack::readFrame(uint32_t index, uint8_t *buffer, size_t capacity, size_t &length)
{
    if (!buffer || index >= _count) return ESP_ERR_INVALID_ARG;
    const Entry &entry = _entries[index];
    if (entry.size > capacity) return ESP_ERR_INVALID_SIZE;
    _seek_us = _io_us = _copy_us = _io_calls = 0;
    uint32_t crc = 0, crc_us = 0;
    esp_err_t result = read(entry.offset, buffer, entry.size, &crc, &crc_us);
    if (result == ESP_OK) {
        if (crc != entry.crc) result = ESP_ERR_INVALID_CRC;
    }
    car_perf_storage(_seek_us, _io_us, _copy_us, crc_us,
                     result == ESP_OK ? entry.size : 0, _io_calls, result == ESP_OK);
    if (result != ESP_OK) return result;
    length = entry.size;
    return ESP_OK;
}
