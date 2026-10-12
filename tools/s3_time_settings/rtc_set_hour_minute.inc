esp_err_t rtc_service_set_hour_minute(uint8_t hour, uint8_t minute)
{
    if (hour > 23 || minute > 59) return ESP_ERR_INVALID_ARG;
    if (!s_status.initialized) return ESP_ERR_INVALID_STATE;
    const time_t now = time(NULL);
    struct tm local = {};
    if (localtime_r(&now, &local) == NULL) return ESP_ERR_INVALID_STATE;
    rtc_service_time_t selected = {
        .year = (uint16_t)(local.tm_year + 1900),
        .month = (uint8_t)(local.tm_mon + 1),
        .day = (uint8_t)local.tm_mday,
        .weekday = (uint8_t)local.tm_wday,
        .hour = hour, .minute = minute, .second = 0,
    };
    if (!is_valid_time(&selected)) return ESP_ERR_INVALID_STATE;
    const pcf85063a_datetime_t device_time = {
        .year = to_component_year(selected.year), .month = selected.month,
        .day = selected.day, .dotw = selected.weekday,
        .hour = hour, .min = minute, .sec = 0,
    };
    // Write the RTC first: a failed I2C write must not silently change the UI clock.
    esp_err_t result = pcf85063a_set_time_date(&s_rtc, device_time);
    if (result == ESP_OK) result = set_system_time(&selected);
    s_status.last_error = result;
    if (result == ESP_OK) {
        s_status.time = selected;
        s_status.time_valid = true;
        ESP_LOGI(TAG, "Manual time saved: %02u:%02u:00", hour, minute);
    }
    return result;
}
