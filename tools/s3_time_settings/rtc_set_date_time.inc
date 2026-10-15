esp_err_t rtc_service_set_date_time(uint16_t year, uint8_t month, uint8_t day,
                                    uint8_t weekday, uint8_t hour, uint8_t minute)
{
    if (!s_status.initialized) return ESP_ERR_INVALID_STATE;
    rtc_service_time_t selected = {
        .year = year, .month = month, .day = day, .weekday = weekday,
        .hour = hour, .minute = minute, .second = 0,
    };
    if (!is_valid_time(&selected) || weekday > 6) return ESP_ERR_INVALID_ARG;
    const pcf85063a_datetime_t device_time = {
        .year = to_component_year(year), .month = month, .day = day, .dotw = weekday,
        .hour = hour, .min = minute, .sec = 0,
    };
    // The RTC has a separate weekday register; preserve the user's selection.
    esp_err_t result = pcf85063a_set_time_date(&s_rtc, device_time);
    if (result == ESP_OK) result = set_system_time(&selected);
    s_status.last_error = result;
    if (result == ESP_OK) {
        s_status.time = selected;
        s_status.time_valid = true;
        ESP_LOGI(TAG, "Manual date/time saved: %04u-%02u-%02u weekday=%u %02u:%02u:00",
                 year, month, day, weekday, hour, minute);
    }
    return result;
}
