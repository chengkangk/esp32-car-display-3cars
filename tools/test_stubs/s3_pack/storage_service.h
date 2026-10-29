#pragma once
#include "esp_err.h"
struct storage_service_lease_t { bool held = false; };
inline esp_err_t storage_service_acquire(storage_service_lease_t *p) { p->held = true; return ESP_OK; }
inline void storage_service_release(storage_service_lease_t *p) { p->held = false; }
