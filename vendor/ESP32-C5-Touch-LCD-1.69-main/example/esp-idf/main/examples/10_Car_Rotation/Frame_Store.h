#pragma once

#include "esp_err.h"
#include "esp_partition.h"
#include <stdint.h>

typedef struct {
    uint32_t offset, size, crc32, index;
} car_frame_entry_t;

typedef struct {
    const esp_partition_t *partition;
    car_frame_entry_t *entries;
    uint32_t count, width, height;
} car_frame_store_t;

esp_err_t car_frame_store_open(car_frame_store_t *store);
esp_err_t car_frame_store_read(car_frame_store_t *store, uint32_t index, uint8_t *buffer,
                               uint32_t capacity, uint32_t *length);
