
// Serialized RTC service entrypoints
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "esp_timer.h"
static SemaphoreHandle_t s_api_mutex;

// First initialization runs in app_main before the monitor and GUI are started.
esp_err_t rtc_service_init(void)
{
    if (s_api_mutex == NULL) s_api_mutex = xSemaphoreCreateMutex();
    if (s_api_mutex == NULL) return ESP_ERR_NO_MEM;
    xSemaphoreTake(s_api_mutex, portMAX_DELAY);
    const esp_err_t result = rtc_internal_init();
    xSemaphoreGive(s_api_mutex);
    return result;
}

#define RTC_SERIALIZED_CALL(call) \
    if (s_api_mutex == NULL) return ESP_ERR_INVALID_STATE; \
    xSemaphoreTake(s_api_mutex, portMAX_DELAY); \
    const esp_err_t result = (call); \
    xSemaphoreGive(s_api_mutex); \
    return result

esp_err_t rtc_service_read_and_sync_system_time(void)
{
    RTC_SERIALIZED_CALL(rtc_internal_read_and_sync_system_time());
}
esp_err_t rtc_service_sync_from_system_time(void)
{
    RTC_SERIALIZED_CALL(rtc_internal_sync_from_system_time());
}
esp_err_t rtc_service_get_status(rtc_service_status_t *status)
{
    if (s_api_mutex == NULL) return ESP_ERR_INVALID_STATE;
    // Clock/status reads run under the GUI lock: never wait behind RTC I/O.
    if (xSemaphoreTake(s_api_mutex, 0) != pdTRUE) return ESP_ERR_TIMEOUT;
    const esp_err_t result = rtc_internal_get_status(status);
    xSemaphoreGive(s_api_mutex);
    return result;
}
esp_err_t rtc_service_get_last_error(void)
{
    if (s_api_mutex == NULL) return ESP_ERR_INVALID_STATE;
    if (xSemaphoreTake(s_api_mutex, 0) != pdTRUE) return ESP_ERR_TIMEOUT;
    const esp_err_t result = rtc_internal_get_last_error();
    xSemaphoreGive(s_api_mutex);
    return result;
}
esp_err_t rtc_service_set_hour_minute(uint8_t hour, uint8_t minute)
{
    if (hour > 23 || minute > 59) return ESP_ERR_INVALID_ARG;
    if (s_api_mutex == NULL) return ESP_ERR_INVALID_STATE;
    const int64_t started = esp_timer_get_time();
    if (xSemaphoreTake(s_api_mutex, pdMS_TO_TICKS(1500)) != pdTRUE) {
        ESP_LOGW(TAG, "Manual save RTC lock timeout after 1500ms");
        return ESP_ERR_TIMEOUT;
    }
    const int64_t acquired = esp_timer_get_time();
    const esp_err_t result = rtc_internal_set_hour_minute(hour, minute);
    xSemaphoreGive(s_api_mutex);
    ESP_LOGI(TAG, "Manual save: wait_ms=%lld operation_ms=%lld result=%s",
             (long long)((acquired - started) / 1000),
             (long long)((esp_timer_get_time() - acquired) / 1000), esp_err_to_name(result));
    return result;
}

esp_err_t rtc_service_set_date_time(uint16_t year, uint8_t month, uint8_t day,
                                    uint8_t weekday, uint8_t hour, uint8_t minute)
{
    if (year < 2026 || year > 2069 || month < 1 || month > 12 ||
            day < 1 || day > 31 || weekday > 6 || hour > 23 || minute > 59)
        return ESP_ERR_INVALID_ARG;
    if (s_api_mutex == NULL) return ESP_ERR_INVALID_STATE;
    const int64_t started = esp_timer_get_time();
    if (xSemaphoreTake(s_api_mutex, pdMS_TO_TICKS(1500)) != pdTRUE) {
        ESP_LOGW(TAG, "Manual save RTC lock timeout after 1500ms");
        return ESP_ERR_TIMEOUT;
    }
    const int64_t acquired = esp_timer_get_time();
    const esp_err_t result = rtc_internal_set_date_time(year, month, day, weekday, hour, minute);
    xSemaphoreGive(s_api_mutex);
    ESP_LOGI(TAG, "Manual calendar save: wait_ms=%lld operation_ms=%lld result=%s",
             (long long)((acquired - started) / 1000),
             (long long)((esp_timer_get_time() - acquired) / 1000), esp_err_to_name(result));
    return result;
}
#undef RTC_SERIALIZED_CALL
