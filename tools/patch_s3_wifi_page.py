"""Keep WLAN scan results usable when the resident service already connected."""
from pathlib import Path

root = Path(__file__).resolve().parents[1]
ui = root / 'vendor/ESP32-S3-Touch-AMOLED-1.8/firmware/brookesia/components/Settings/ui'

def replace_once(text, old, new, count=1):
    if text.count(new) == count:
        return text
    assert text.count(old) == count, f'Unexpected WLAN source: {old[:80]}'
    return text.replace(old, new)

header = ui / 'WlanPage.hpp'
text = header.read_text(encoding='utf-8')
text = replace_once(text, '    bool sta_config_snapshot_valid = false;',
                    '    bool sta_config_snapshot_valid = false;\n    bool sta_connected_snapshot = false;')
text = replace_once(text, '    std::atomic_bool wifi_enabled{false};',
                    '    std::atomic_bool wifi_enabled{false};\n    std::atomic_bool scan_requested{false};')
text = replace_once(text, '    std::atomic_bool scan_requested{false};',
                    '    std::atomic_bool scan_requested{false};\n    std::atomic_uint scan_retry_count{0};')
header.write_text(text, encoding='utf-8')

source = ui / 'WlanPage.cpp'
text = source.read_text(encoding='utf-8')
text = replace_once(text, '        page_active = true;\n        xTaskNotifyGive(wifi_TaskHandle);',
                    '        scan_requested = wifi_enabled.load();\n        page_active = true;\n        xTaskNotifyGive(wifi_TaskHandle);')
text = replace_once(text, '        Wifi_state = WIFICLOSE;\n        wifi_enabled = false;',
                    '        page_generation.fetch_add(1);\n        scan_requested = false;\n        Wifi_state = WIFICLOSE;\n        wifi_enabled = false;')
text = replace_once(text, '        wifi_enabled = true;\n        _nvs_param_map[NVS_KEY_WIFI_ENABLE] = true;',
                    '        page_generation.fetch_add(1);\n        wifi_enabled = true;\n        _nvs_param_map[NVS_KEY_WIFI_ENABLE] = true;')
text = replace_once(text, '''                } else if (self->wifi_enabled.load()) {
                    self->Wifi_state = WIFIOPEN;
                }''', '''                } else if (self->wifi_enabled.load()) {
                    self->Wifi_state = WIFIOPEN;
                    self->scan_retry_count = 0;
                    self->scan_requested = true;
                }''', count=2)
text = replace_once(text, '            if (self->page_active && self->wifi_enabled && self->Wifi_state == WIFIOPEN)',
                    '            // Connection events must not consume a pending list refresh.\n            if (self->page_active && self->wifi_enabled && self->scan_requested.exchange(false))')
text = replace_once(text, '        bool config_valid = false;',
                    '        bool config_valid = false;\n        bool connected = false;')
text = replace_once(text, '        wifi_config_t wifi_config = {};\n        bool config_valid = false;',
                    '''        // Rebuilding hidden rows can leave the list at its old bottom offset.
        lv_obj_add_flag(self->list1, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_scroll_dir(self->list1, LV_DIR_VER);
        lv_obj_update_layout(self->list1);
        lv_obj_scroll_to_y(self->list1, 0, LV_ANIM_OFF);
        ESP_UTILS_LOGI("WLAN list refreshed: height=%d bottom=%d",
                       (int)lv_obj_get_height(self->list1), (int)lv_obj_get_scroll_bottom(self->list1));

        wifi_config_t wifi_config = {};
        bool config_valid = false;''')
text = replace_once(text, '        list1 = settings_ui::create_content_list(page_root);',
                    '''        list1 = settings_ui::create_content_list(page_root);
        lv_obj_add_event_cb(list1, [](lv_event_t *e) {
            auto *list = static_cast<lv_obj_t *>(lv_event_get_current_target(e));
            ESP_UTILS_LOGI("WLAN scroll: event=%d y=%d top=%d bottom=%d",
                           (int)lv_event_get_code(e), (int)lv_obj_get_scroll_y(list),
                           (int)lv_obj_get_scroll_top(list), (int)lv_obj_get_scroll_bottom(list));
        }, LV_EVENT_SCROLL_BEGIN, nullptr);''')
text = replace_once(text, '            config_valid = true;',
                    '            config_valid = true;\n            connected = self->sta_connected_snapshot;')
text = replace_once(text, '        if (self->Wifi_state == CONNECTED && has_stored_ssid) {',
                    '        if (connected && has_stored_ssid) {\n            self->Wifi_state = CONNECTED;')
old = '''                lv_obj_remove_flag(self->spinner, LV_OBJ_FLAG_HIDDEN);
                lv_obj_add_state(self->wlan_switch, LV_STATE_DISABLED);
                lv_obj_add_flag(self->list1, LV_OBJ_FLAG_HIDDEN);

                self->post_worker_command(WorkerCommand::RECONNECT);'''
new = '''                // The resident service owns automatic reconnect. Keep the
                // scanned list and switch usable even if no new IP event arrives.
                ESP_UTILS_LOGI("Saved network disconnected; scan list remains available");'''
text = replace_once(text, old, new)
anchor = '                const esp_err_t config_result = esp_wifi_get_config(WIFI_IF_STA, &sta_config);'
text = replace_once(text, anchor, anchor + '''
                // Query the driver in the worker, never in the GUI callback.
                wifi_ap_record_t connected_ap = {};
                const bool connected = esp_wifi_sta_get_ap_info(&connected_ap) == ESP_OK;
                ESP_UTILS_LOGI("Scan completed: connected=%d; publishing usable WLAN list", connected);''')
text = replace_once(text, '                self->sta_config_snapshot_valid = config_result == ESP_OK;',
                    '                self->sta_config_snapshot_valid = config_result == ESP_OK;\n                self->sta_connected_snapshot = connected;')
text = replace_once(text, '                    self->scan_requested = true;',
                    '                    self->scan_retry_count = 0;\n                    self->scan_requested = true;', count=2)
text = replace_once(text, '        scan_requested = wifi_enabled.load();',
                    '        scan_retry_count = 0;\n        scan_requested = wifi_enabled.load();')
if 'scan_wifi_networks(self->ap_info' not in text:
    start = text.index('                // Start the Wi-Fi scan\n')
    end = text.index('                self->scanned_ap_count = number;', start)
    text = text[:start] + '''                // Serialize scans with the resident service's start/reconnect.
                esp_err_t ret = brookesia::system_status::scan_wifi_networks(self->ap_info, number, ap_count);
                if ((ret != ESP_OK || number == 0) && self->scan_retry_count.load() < 3 &&
                        self->page_active && self->wifi_enabled &&
                        self->page_generation.load() == scan_generation) {
                    ++self->scan_retry_count;
                    ESP_UTILS_LOGW("WLAN scan retry %u: %s, records=%u",
                                   self->scan_retry_count.load(), esp_err_to_name(ret), number);
                    vTaskDelay(pdMS_TO_TICKS(1000));
                    self->scan_requested = true;
                    continue;
                }
                if (ret != ESP_OK) {
                    ESP_UTILS_LOGW("WLAN scan failed after retries: %s", esp_err_to_name(ret));
                    number = 0;
                }
''' + text[end:]
source.write_text(text, encoding='utf-8')

service = ui.parents[1] / 'system_status'
header = service / 'include/system_status.hpp'
text = header.read_text(encoding='utf-8')
text = replace_once(text, 'esp_err_t request_wifi_connect();', '''esp_err_t request_wifi_connect();

/** Blocking worker-only scan, serialized with the resident reconnect policy. */
esp_err_t scan_wifi_networks(wifi_ap_record_t *records, uint16_t &count, uint16_t &total);''')
header.write_text(text, encoding='utf-8')
source = service / 'system_status.cpp'
text = source.read_text(encoding='utf-8')
text = replace_once(text, '    esp_err_t requestWifiConnect()\n', '''    esp_err_t scanWifiNetworks(wifi_ap_record_t *records, uint16_t &count, uint16_t &total)
    {
        total = 0;
        if (!records || count == 0) return ESP_ERR_INVALID_ARG;
        SemaphoreLock wifi_lock(_wifi_mutex);
        if (!wifi_lock.isLocked() || !_running.load() || !_wifi_enabled.load() || !_wifi_started.load()) {
            count = 0;
            return ESP_ERR_INVALID_STATE;
        }
        esp_err_t result = esp_wifi_scan_start(nullptr, true);
        if (result == ESP_OK) result = esp_wifi_scan_get_ap_num(&total);
        if (result == ESP_OK) result = esp_wifi_scan_get_ap_records(&count, records);
        if (result != ESP_OK) {
            count = 0;
            (void)esp_wifi_clear_ap_list();
        }
        return result;
    }

    esp_err_t requestWifiConnect()
''')
text = replace_once(text, 'esp_err_t request_wifi_connect()\n', '''esp_err_t scan_wifi_networks(wifi_ap_record_t *records, uint16_t &count, uint16_t &total)
{
    return monitor().scanWifiNetworks(records, count, total);
}

esp_err_t request_wifi_connect()
''')
source.write_text(text, encoding='utf-8')
print('WLAN page: worker connection snapshot; no redundant scan-result reconnect')
