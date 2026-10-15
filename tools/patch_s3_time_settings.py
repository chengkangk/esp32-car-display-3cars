"""Install the Settings calendar rollers and RTC manual-time API reproducibly."""
from pathlib import Path
import shutil
import re

root = Path(__file__).resolve().parents[1]
components = root / 'vendor/ESP32-S3-Touch-AMOLED-1.8/firmware/brookesia/components'
templates = root / 'tools/s3_time_settings'

def replace(path, old, new):
    text = path.read_text(encoding='utf-8')
    if new in text:
        return
    assert text.count(old) == 1, f'Unexpected source in {path}: {old[:60]}'
    path.write_text(text.replace(old, new), encoding='utf-8')

for name in ('TimePage.hpp', 'TimePage.cpp'):
    target = components / 'Settings/ui' / name
    if not target.exists() or target.read_bytes() != (templates / name).read_bytes():
        shutil.copyfile(templates / name, target)
hpp = components / 'Settings/Settings.hpp'
cpp = components / 'Settings/Settings.cpp'
replace(hpp, '#include "./ui/AboutPage.hpp"', '#include "./ui/TimePage.hpp"\n#include "./ui/AboutPage.hpp"')
replace(hpp, '            About,', '            Time,\n            About,')
replace(cpp, '        add_button_with_arrow(&battery, "Power");', '        add_button_with_arrow(LV_SYMBOL_SETTINGS, "Time");\n        add_button_with_arrow(&battery, "Power");')
replace(cpp, '        else if (strcmp(txt, "About") == 0)', '''        else if (strcmp(txt, "Time") == 0)
        {
            lv_async_call(open_page_async_cb, (void *)"Time");
        }
        else if (strcmp(txt, "About") == 0)''')
replace(cpp, '        else if (strcmp(page_name, "About") == 0)', '''        else if (strcmp(page_name, "Time") == 0)
        {
            active_page = ActivePage::Time;
            TimePage::requestInstance(false, false)->run();
        }
        else if (strcmp(page_name, "About") == 0)''')
replace(cpp, '        case ActivePage::About:', '''        case ActivePage::Time:
            TimePage::requestInstance(false, false)->close();
            break;
        case ActivePage::About:''')
replace(components / 'Settings/CMakeLists.txt',
        'file(GLOB_RECURSE PROJ_SRCS_CPP ${PROJ_SRC}/*.cpp)',
        '''file(GLOB_RECURSE PROJ_SRCS_CPP ${PROJ_SRC}/*.cpp)
# Explicitly track the added page even in an existing configured build.
list(APPEND PROJ_SRCS_CPP ${PROJ_SRC}/ui/TimePage.cpp)
list(REMOVE_DUPLICATES PROJ_SRCS_CPP)''')
rtc_h = components / 'rtc_service/include/rtc_service.h'
replace(rtc_h, 'esp_err_t rtc_service_get_last_error(void);', '''esp_err_t rtc_service_get_last_error(void);

/** Set local hour/minute, preserve today's date, reset seconds and update RTC/system. */
esp_err_t rtc_service_set_hour_minute(uint8_t hour, uint8_t minute);''')
replace(rtc_h, 'esp_err_t rtc_service_set_hour_minute(uint8_t hour, uint8_t minute);',
        '''esp_err_t rtc_service_set_hour_minute(uint8_t hour, uint8_t minute);

/** Set local calendar date, weekday (Sunday=0), hour and minute; reset seconds. */
esp_err_t rtc_service_set_date_time(uint16_t year, uint8_t month, uint8_t day,
                                    uint8_t weekday, uint8_t hour, uint8_t minute);''')
rtc_c = components / 'rtc_service/rtc_service.c'
replace(components / 'rtc_service/CMakeLists.txt',
        '        waveshare__pcf85063a',
        '        waveshare__pcf85063a\n    PRIV_REQUIRES esp_timer')
# RTC stores local calendar time. mktime applies the active TZ exactly once,
# including after SNTP has selected CST-8. Raw calendar-as-UTC causes +8 hours.
replace(rtc_c, '''    const int64_t seconds = to_unix_seconds(time);
    const time_t epoch = (time_t)seconds;
    if ((int64_t)epoch != seconds) {''', '''    struct tm local = {
        .tm_year = time->year - 1900, .tm_mon = time->month - 1,
        .tm_mday = time->day, .tm_hour = time->hour,
        .tm_min = time->minute, .tm_sec = time->second, .tm_isdst = -1,
    };
    const time_t epoch = mktime(&local);
    if (epoch == (time_t)-1) {''')
if '// Serialized RTC service entrypoints' not in rtc_c.read_text(encoding='utf-8'):
    old_template = '''esp_err_t rtc_service_set_hour_minute(uint8_t hour, uint8_t minute)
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
    esp_err_t result = pcf85063a_set_time_date(&s_rtc, device_time);
    if (result == ESP_OK) result = set_system_time(&selected);
    s_status.last_error = result;
    if (result == ESP_OK) {
        s_status.time = selected;
        s_status.time_valid = true;
    }
    return result;
}

'''
    replace(rtc_c, 'esp_err_t rtc_service_get_last_error(void)', old_template + 'esp_err_t rtc_service_get_last_error(void)')
# A manual write and the resident periodic/SNTP sync must be one serialized
# operation, otherwise a background sample can overwrite the user's selection.
text = rtc_c.read_text(encoding='utf-8')
if '// Serialized RTC service entrypoints' not in text:
    names = ('init', 'read_and_sync_system_time', 'sync_from_system_time',
             'get_status', 'get_last_error', 'set_hour_minute')
    for name in names:
        text = re.sub(r'\brtc_service_' + name + r'\b', 'rtc_internal_' + name, text)
    # The initializer calls this before its definition.
    text = text.replace('static const char *TAG',
                        'static esp_err_t rtc_internal_read_and_sync_system_time(void);\n\nstatic const char *TAG')
    for name in names:
        text = text.replace('esp_err_t rtc_internal_' + name + '(',
                            'static esp_err_t rtc_internal_' + name + '(')
    text = text.replace('static static esp_err_t', 'static esp_err_t')
    text = text.rstrip() + '\n' + (templates / 'rtc_serialized.inc').read_text(encoding='utf-8')
else:
    # Refresh wrappers when the template changes, without re-renaming internals.
    text = text.split('// Serialized RTC service entrypoints', 1)[0].rstrip() + '\n' + (templates / 'rtc_serialized.inc').read_text(encoding='utf-8')
if 'static esp_err_t rtc_internal_set_date_time(' not in text:
    anchor = 'static esp_err_t rtc_internal_get_last_error(void)'
    assert text.count(anchor) == 1, 'RTC internal function anchor changed'
    new_api = (templates / 'rtc_set_date_time.inc').read_text(encoding='utf-8')
    new_api = new_api.replace('esp_err_t rtc_service_set_date_time(', 'static esp_err_t rtc_internal_set_date_time(', 1)
    text = text.replace(anchor, new_api + '\n' + anchor)
text = text.replace('''                if (delta <= RTC_SYNC_THRESHOLD_SECONDS && delta >= -RTC_SYNC_THRESHOLD_SECONDS) {
                    return ESP_OK;
                }''', '''                if (delta <= RTC_SYNC_THRESHOLD_SECONDS && delta >= -RTC_SYNC_THRESHOLD_SECONDS) {
                    s_status.time = current;
                    s_status.time_valid = true;
                    return ESP_OK;
                }''')
if text != rtc_c.read_text(encoding='utf-8'):
    rtc_c.write_text(text, encoding='utf-8')
print('Settings calendar rollers and RTC manual-time API ready')
