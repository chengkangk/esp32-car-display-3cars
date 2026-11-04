#include "material.hpp"
#include "FrameSlots.hpp"
#include "src/misc/cache/instance/lv_image_cache.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_jpeg_dec.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <algorithm>
#include <cstdint>
#include <cstring>

#if OBD_EMBEDDED_MATERIAL
extern const uint8_t material_start[] asm("_binary_obd_material_start");
extern const uint8_t material_end[] asm("_binary_obd_material_end");
#endif

namespace app {
namespace {
lv_image_dsc_t *frames;
unsigned cars = 0, dashboard = 0;
[[maybe_unused]] uint32_t word(const uint8_t *p) {
    return uint32_t(p[0]) | (uint32_t(p[1]) << 8) | (uint32_t(p[2]) << 16) | (uint32_t(p[3]) << 24);
}
struct Buffer { uint8_t *pixels = nullptr; lv_image_dsc_t image = {}; };
Buffer buffers[FrameSlots::count];
FrameSlots ownership;
portMUX_TYPE publication_lock = portMUX_INITIALIZER_UNLOCKED;
TaskHandle_t decoder_task = nullptr;
jpeg_dec_handle_t decoder = nullptr;
unsigned requested_key = UINT32_MAX;
bool requested_dashboard = false;
uint64_t request_sequence = 0, published = 0;
uint64_t shown_sequence[2] = {};
int showing[2] = {-1, -1};
size_t capacity = 0;

void decode_task(void *) {
    uint64_t completed = 0;
    uint32_t decoded = 0, failed = 0;
    int64_t decode_us = 0, stats_at = esp_timer_get_time();
    uint64_t published_at = 0;
    while (true) {
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        while (true) {
            portENTER_CRITICAL(&publication_lock);
            const unsigned key = requested_key;
            const bool is_dashboard = requested_dashboard;
            const uint64_t sequence = request_sequence;
            const int slot = key < cars + dashboard && sequence != completed ? ownership.claim(key, is_dashboard, sequence) : -1;
            portEXIT_CRITICAL(&publication_lock);
            if (slot < 0) break;
            const auto &source = frames[key];
            jpeg_dec_io_t io = {};
            io.inbuf = const_cast<uint8_t *>(source.data);
            io.inbuf_len = static_cast<int>(source.data_size);
            jpeg_dec_header_info_t info = {};
            int bytes = 0;
            const int64_t started = esp_timer_get_time();
            bool ok = jpeg_dec_parse_header(decoder, &io, &info) == JPEG_ERR_OK &&
                info.width == source.header.w && info.height == source.header.h &&
                jpeg_dec_get_outbuf_len(decoder, &bytes) == JPEG_ERR_OK && bytes > 0 && size_t(bytes) <= capacity;
            if (ok) {
                io.outbuf = buffers[slot].pixels;
                ok = jpeg_dec_process(decoder, &io) == JPEG_ERR_OK;
            }
            decode_us += esp_timer_get_time() - started;
            if (ok) {
                auto &image = buffers[slot].image;
                image = {};
                image.header.magic = LV_IMAGE_HEADER_MAGIC;
                image.header.cf = LV_COLOR_FORMAT_RGB565;
                image.header.w = info.width;
                image.header.h = info.height;
                image.header.stride = info.width * 2;
                image.data_size = bytes;
                image.data = buffers[slot].pixels;
                ++decoded;
            } else {
                if (!failed) ESP_LOGE("obd_decode", "JPEG decode failed at key=%u", key);
                ++failed;
            }
            portENTER_CRITICAL(&publication_lock);
            if (ok && requested_dashboard == is_dashboard) ownership.publish(slot);
            else ownership.discard(slot);
            completed = sequence;
            const uint64_t presented = published;
            portEXIT_CRITICAL(&publication_lock);
            const int64_t time = esp_timer_get_time();
            if (time - stats_at >= 5000000) {
                ESP_LOGI("obd_decode", "RGB565 worker: decoded=%lu failed=%lu mean_us=%lld UI_publications=%llu interval_ms=%lld",
                    static_cast<unsigned long>(decoded), static_cast<unsigned long>(failed),
                    static_cast<long long>(decode_us / std::max<uint32_t>(1, decoded + failed)),
                    static_cast<unsigned long long>(presented - published_at), static_cast<long long>((time - stats_at) / 1000));
                stats_at = time; published_at = presented; decoded = failed = 0; decode_us = 0;
            }
        }
    }
}
}
bool init_material() {
#if OBD_EMBEDDED_MATERIAL
    const auto *data = material_start;
    const size_t bytes = material_end - material_start;
    if (bytes < 24 || std::memcmp(data, "OBDMAT01", 8) || word(data + 8) != 1 || word(data + 20) != bytes)
        return false;
    const unsigned car_count = word(data + 12), dash_count = word(data + 16);
    if (!car_count || car_count > 1440 || !dash_count || dash_count > 120) return false;
    const unsigned count = car_count + dash_count;
    size_t end = 24 + size_t(count) * 16;
    if (end > bytes) return false;
    auto *parsed = static_cast<lv_image_dsc_t *>(heap_caps_calloc(count, sizeof(lv_image_dsc_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    if (!parsed) return false;
    for (unsigned i = 0; i < count; ++i) {
        const auto *entry = data + 24 + i * 16;
        const uint32_t offset = word(entry), size = word(entry + 4);
        const uint32_t width = word(entry + 8), height = word(entry + 12);
        if (offset != end || size < 4 || size > bytes - end || !width || !height || width > 466 || height > 466 ||
            data[offset] != 0xff || data[offset + 1] != 0xd8) {
            heap_caps_free(parsed);
            return false;
        }
        auto &image = parsed[i];
        image.header.magic = LV_IMAGE_HEADER_MAGIC;
        image.header.cf = LV_COLOR_FORMAT_RAW;
        image.header.w = width;
        image.header.h = height;
        image.data_size = size;
        image.data = data + offset;
        end += size;
    }
    if (end != bytes) { heap_caps_free(parsed); return false; }
    for (unsigned i = 0; i < count; ++i) {
        const size_t padded = ((parsed[i].header.w + 15) & ~15u) * ((parsed[i].header.h + 15) & ~15u) * 2u;
        capacity = std::max(capacity, padded);
    }
    jpeg_dec_config_t config = DEFAULT_JPEG_DEC_CONFIG();
    config.output_type = JPEG_PIXEL_FORMAT_RGB565_LE;
    bool ready = jpeg_dec_open(&config, &decoder) == JPEG_ERR_OK;
    for (auto &buffer : buffers) {
        buffer.pixels = static_cast<uint8_t *>(heap_caps_aligned_alloc(16, capacity, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
        ready = ready && buffer.pixels;
    }
    if (!ready) {
        for (auto &buffer : buffers) heap_caps_free(buffer.pixels);
        if (decoder) jpeg_dec_close(decoder);
        heap_caps_free(parsed);
        return false;
    }
    frames = parsed; cars = car_count; dashboard = dash_count;
    if (xTaskCreatePinnedToCore(decode_task, "obd_jpeg", 6144, nullptr, 3, &decoder_task, 1) != pdPASS) {
        for (auto &buffer : buffers) heap_caps_free(buffer.pixels);
        jpeg_dec_close(decoder); heap_caps_free(parsed); frames = nullptr; cars = dashboard = 0;
        return false;
    }
    ESP_LOGI("obd_material", "Material ready: car=%u frames, dashboard=%u frames, bytes=%u", cars, dashboard, unsigned(bytes));
    ESP_LOGI("obd_material", "Background RGB565 decode: 4 bounded PSRAM buffers, capacity=%u each", unsigned(capacity));
    return true;
#else
    ESP_LOGI("obd_material", "Procedural placeholder; no embedded material configured");
    return false;
#endif
}
unsigned car_frame_count() { return cars; }
unsigned dashboard_frame_count() { return dashboard; }
const lv_image_dsc_t *car_frame(unsigned index) { return cars ? &frames[index % cars] : nullptr; }
const lv_image_dsc_t *dashboard_frame(unsigned index) { return dashboard ? &frames[cars + index % dashboard] : nullptr; }
bool present_material(lv_obj_t *image, bool is_dashboard, unsigned index) {
    const unsigned count = is_dashboard ? dashboard : cars;
    if (!count || !decoder_task) return false;
    const unsigned key = (is_dashboard ? cars : 0) + index % count;
    const unsigned kind = is_dashboard ? 1 : 0;
    portENTER_CRITICAL(&publication_lock);
    const bool changed = key != requested_key || is_dashboard != requested_dashboard;
    if (changed) { requested_key = key; requested_dashboard = is_dashboard; ++request_sequence; }
    const int selected = ownership.take(is_dashboard, shown_sequence[kind]);
    if (selected >= 0) shown_sequence[kind] = ownership.slots[selected].sequence;
    portEXIT_CRITICAL(&publication_lock);
    if (changed) xTaskNotifyGive(decoder_task);
    if (selected < 0) return showing[kind] >= 0;
    const int previous = showing[kind];
    lv_image_set_src(image, &buffers[selected].image);
    lv_obj_remove_flag(image, LV_OBJ_FLAG_HIDDEN);
    showing[kind] = selected;
    if (previous >= 0) {
        lv_image_cache_drop(&buffers[previous].image);
        portENTER_CRITICAL(&publication_lock);
        ownership.release(previous);
        portEXIT_CRITICAL(&publication_lock);
    }
    portENTER_CRITICAL(&publication_lock);
    ++published;
    portEXIT_CRITICAL(&publication_lock);
    return true;
}
}
