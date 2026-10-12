"""Install the Settings hour/minute rollers and RTC manual-time API reproducibly."""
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
    replace(rtc_c, 'esp_err_t rtc_service_get_last_error(void)', (templates / 'rtc_set_hour_minute.inc').read_text(encoding='utf-8') + 'esp_err_t rtc_service_get_last_error(void)')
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
if text != rtc_c.read_text(encoding='utf-8'):
    rtc_c.write_text(text, encoding='utf-8')
print('Settings Time rollers and RTC manual-time API ready')
