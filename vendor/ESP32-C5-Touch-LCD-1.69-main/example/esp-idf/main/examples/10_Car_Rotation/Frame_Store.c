#include "Frame_Store.h"

#include "esp_log.h"
#include "esp_rom_crc.h"
#include <stdlib.h>
#include <string.h>

static const char *TAG = "frame_store";
typedef struct {
    char magic[8];
    uint32_t version, count, width, height, total, table_crc, payload_crc, header_crc;
    uint8_t reserved[24];
} car_pack_header_t;
_Static_assert(sizeof(car_pack_header_t) == 64, "Pack header layout mismatch");
_Static_assert(sizeof(car_frame_entry_t) == 16, "Pack entry layout mismatch");

static esp_err_t open_bank(const char *name, car_frame_store_t *store)
{
    car_pack_header_t header;
    esp_err_t ret;
    car_frame_entry_t *entries = NULL;
    uint8_t *scratch = NULL;
    const esp_partition_t *part = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, 0x40, name);
    if (!part) return ESP_ERR_NOT_FOUND;
    if ((ret = esp_partition_read(part, 0, &header, sizeof(header))) != ESP_OK) return ret;
    const uint32_t expected_header_crc = header.header_crc;
    header.header_crc = 0;
    if (memcmp(header.magic, "CARPK01\0", 8) || header.version != 1 ||
        esp_rom_crc32_le(0, (const uint8_t *)&header, sizeof(header)) != expected_header_crc ||
        !header.count || header.count > 4096 || header.width != 280 || header.height != 240) {
        return ESP_ERR_INVALID_ARG;
    }
    const uint32_t table_size = header.count * sizeof(*entries);
    const uint32_t table_end = sizeof(header) + table_size;
    if (header.total > part->size || table_end > header.total) return ESP_ERR_INVALID_SIZE;
    entries = malloc(table_size);
    scratch = malloc(16384);
    if (!entries || !scratch) { ret = ESP_ERR_NO_MEM; goto fail; }
    ret = esp_partition_read(part, sizeof(header), entries, table_size);
    if (ret != ESP_OK) goto fail;
    if (esp_rom_crc32_le(0, (const uint8_t *)entries, table_size) != header.table_crc) {
        ret = ESP_ERR_INVALID_CRC; goto fail;
    }
    uint32_t previous_end = table_end;
    for (uint32_t i = 0; i < header.count; i++) {
        const car_frame_entry_t *entry = &entries[i];
        if (entry->index != i || entry->offset < previous_end || entry->offset > header.total ||
            entry->size < 4 || entry->size > 65536 || entry->size > header.total - entry->offset) {
            ret = ESP_ERR_INVALID_SIZE; goto fail;
        }
        previous_end = entry->offset + entry->size;
    }
    uint32_t crc = 0;
    for (uint32_t offset = table_end; offset < header.total;) {
        uint32_t amount = header.total - offset;
        if (amount > 16384) amount = 16384;
        ret = esp_partition_read(part, offset, scratch, amount);
        if (ret != ESP_OK) goto fail;
        crc = esp_rom_crc32_le(crc, scratch, amount);
        offset += amount;
    }
    if (crc != header.payload_crc) { ret = ESP_ERR_INVALID_CRC; goto fail; }
    free(scratch);
    *store = (car_frame_store_t){part, entries, header.count, header.width, header.height};
    ESP_LOGI(TAG, "verified bank=%s frames=%lu size=%lu dimensions=%lux%lu", name,
             (unsigned long)header.count, (unsigned long)header.total,
             (unsigned long)header.width, (unsigned long)header.height);
    return ESP_OK;
fail:
    free(entries);
    free(scratch);
    return ret;
}

esp_err_t car_frame_store_open(car_frame_store_t *store)
{
    if (!store) return ESP_ERR_INVALID_ARG;
    memset(store, 0, sizeof(*store));
    esp_err_t ret = open_bank("frames_a", store);
    if (ret == ESP_OK) return ESP_OK;
    ESP_LOGW(TAG, "bank A unavailable: %s", esp_err_to_name(ret));
    ret = open_bank("frames_b", store);
    if (ret != ESP_OK) ESP_LOGE(TAG, "no valid material bank: %s", esp_err_to_name(ret));
    return ret;
}

esp_err_t car_frame_store_read(car_frame_store_t *store, uint32_t index, uint8_t *buffer,
                               uint32_t capacity, uint32_t *length)
{
    if (!store || !store->partition || !buffer || !length || index >= store->count) return ESP_ERR_INVALID_ARG;
    const car_frame_entry_t *entry = &store->entries[index];
    if (entry->size > capacity) return ESP_ERR_INVALID_SIZE;
    esp_err_t ret = esp_partition_read(store->partition, entry->offset, buffer, entry->size);
    if (ret != ESP_OK) return ret;
    if (esp_rom_crc32_le(0, buffer, entry->size) != entry->crc32) return ESP_ERR_INVALID_CRC;
    *length = entry->size;
    return ESP_OK;
}
