#include "ScreenPower.hpp"
#include "PowerKeyEvents.hpp"
#include <atomic>
#include "bsp/esp-bsp.h"
#include "driver/i2c_master.h"
#include "esp_log.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "lvgl.h"

extern "C" esp_err_t bsp_car_screen_set_enabled(bool enabled);

namespace {
const char *TAG = "screen_power";
// AXP2101 REG41/49: short, press and release. Time the 3s hold in software.
constexpr uint8_t KEY_MASK = power_key::MASK;
i2c_master_dev_handle_t pmu = nullptr;
std::atomic<bool> off{false};
std::atomic<uint32_t> screen_requests{0};
std::atomic<bool> menu_pending{false}, menu_visible{false};
enum class Command { None, Restart, PowerOff };
std::atomic<Command> command{Command::None};
std::atomic<bool> command_busy{false};
std::atomic<esp_err_t> command_error{ESP_OK};
lv_obj_t *dialog = nullptr, *dialog_status = nullptr;
bool started = false;

esp_err_t read(uint8_t reg, uint8_t &value)
{
    return i2c_master_transmit_receive(pmu, &reg, 1, &value, 1, 100);
}
esp_err_t write(uint8_t reg, uint8_t value)
{
    const uint8_t data[] = {reg, value};
    return i2c_master_transmit(pmu, data, sizeof(data), 100);
}

void key_task(void *)
{
    uint32_t failures = 0;
    power_key::Events keys;
    while (true) {
        vTaskDelay(pdMS_TO_TICKS(100));
        uint8_t irq = 0;
        esp_err_t result = read(0x49, irq);
        if (result == ESP_OK && (irq & KEY_MASK)) {
            // Clear only observed W1C key flags; don't erase a release arriving
            // between this read and write, or touch battery/charger events.
            result = write(0x49, irq & KEY_MASK);
        }
        if (result != ESP_OK) {
            if (failures++ % 50 == 0) ESP_LOGW(TAG, "Read/clear PWR event: %s", esp_err_to_name(result));
        } else failures = 0;
        const auto action = result == ESP_OK
            ? keys.consume(irq, static_cast<uint32_t>(esp_timer_get_time() / 1000))
            : power_key::Action::None;
        if (action == power_key::Action::ShowMenu) {
            menu_pending.store(true);
            ESP_LOGI(TAG, "PWR held 3s: power menu requested");
        } else if (action == power_key::Action::ToggleScreen) {
            screen_requests.fetch_add(1);
            ESP_LOGI(TAG, "PWR short press");
        }
        const auto chosen = command.exchange(Command::None);
        if (chosen == Command::None) continue;
        ESP_LOGW(TAG, "Power menu selected: %s", chosen == Command::Restart ? "restart" : "power off");
        uint8_t common = 0;
        result = read(0x10, common);
        if (result == ESP_OK)
            result = write(0x10, (common & ~0x03U) | (chosen == Command::Restart ? 0x02U : 0x01U));
        if (chosen == Command::Restart) {
            if (result != ESP_OK) ESP_LOGW(TAG, "PMIC restart failed: %s; restarting SoC", esp_err_to_name(result));
            vTaskDelay(pdMS_TO_TICKS(500));
            esp_restart();
        } else {
            if (result == ESP_OK) {
                vTaskDelay(pdMS_TO_TICKS(500));
                uint8_t state = 0;
                result = read(0x01, state);
                // If the CPU is still running with PMIC on, do not report success.
                if (result == ESP_OK && (state & 0x10U)) result = ESP_ERR_INVALID_STATE;
            }
            if (result != ESP_OK) {
                ESP_LOGE(TAG, "Power off not confirmed: %s", esp_err_to_name(result));
                command_busy.store(false);
                command_error.store(result);
            }
        }
    }
}

void close_dialog()
{
    if (dialog) lv_obj_delete(dialog);
    dialog = nullptr;
    dialog_status = nullptr;
    menu_visible.store(false);
}

void cancel_callback(lv_event_t *)
{
    if (command_busy.load()) return;
    close_dialog();
    ESP_LOGI(TAG, "Power menu cancelled; current App resumed");
}
void choose_callback(lv_event_t *event)
{
    if (command_busy.exchange(true)) return;
    const auto choice = static_cast<Command>(reinterpret_cast<uintptr_t>(lv_event_get_user_data(event)));
    if (dialog_status) lv_label_set_text(dialog_status, choice == Command::Restart ? "Restarting..." : "Powering off...");
    // Ignore additional taps once a command has been queued.
    lv_obj_remove_flag(dialog, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_state(dialog, LV_STATE_DISABLED);
    command.store(choice);
}

void show_dialog()
{
    if (dialog) return;
    const int width = lv_display_get_horizontal_resolution(lv_display_get_default());
    const int height = lv_display_get_vertical_resolution(lv_display_get_default());
    dialog = lv_obj_create(lv_layer_top());
    lv_obj_remove_style_all(dialog);
    lv_obj_set_size(dialog, width, height);
    lv_obj_set_pos(dialog, 0, 0);
    lv_obj_set_style_bg_color(dialog, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(dialog, LV_OPA_80, 0);
    lv_obj_remove_flag(dialog, static_cast<lv_obj_flag_t>(LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_EVENT_BUBBLE));
    lv_obj_t *card = lv_obj_create(dialog);
    lv_obj_remove_style_all(card);
    const int card_width = width - 48;
    lv_obj_set_size(card, card_width, 248);
    lv_obj_center(card);
    lv_obj_set_style_radius(card, 22, 0);
    lv_obj_set_style_bg_color(card, lv_color_hex(0x141f30), 0);
    lv_obj_set_style_bg_opa(card, LV_OPA_COVER, 0);
    lv_obj_set_style_text_color(card, lv_color_hex(0xeaf5ff), 0);
    lv_obj_set_style_text_font(card, &lv_font_montserrat_18, 0);
    lv_obj_remove_flag(card, static_cast<lv_obj_flag_t>(LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_EVENT_BUBBLE));
    dialog_status = lv_label_create(card);
    lv_label_set_text(dialog_status, "Power");
    lv_obj_set_style_text_font(dialog_status, &lv_font_montserrat_22, 0);
    lv_obj_set_width(dialog_status, card_width - 40);
    lv_obj_set_style_text_align(dialog_status, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_pos(dialog_status, 20, 22);
    const char *labels[] = {LV_SYMBOL_REFRESH " Restart", LV_SYMBOL_POWER " Power off", "Cancel"};
    for (int i = 0; i < 3; ++i) {
        lv_obj_t *button = lv_button_create(card);
        lv_obj_remove_style_all(button);
        const int button_width = (card_width - 48) / 2;
        lv_obj_set_size(button, i == 2 ? card_width - 32 : button_width, 64);
        lv_obj_set_pos(button, i == 2 ? 16 : 20 + i * (button_width + 8), i == 2 ? 160 : 76);
        if (i == 2) lv_obj_set_ext_click_area(button, 6);
        lv_obj_set_style_radius(button, 14, 0);
        lv_obj_set_style_bg_color(button, lv_color_hex(i == 1 ? 0x913f4f : i == 0 ? 0x527ee0 : 0x253d64), 0);
        lv_obj_set_style_bg_opa(button, LV_OPA_COVER, 0);
        lv_obj_remove_flag(button, LV_OBJ_FLAG_EVENT_BUBBLE);
        lv_obj_t *label = lv_label_create(button);
        lv_label_set_text(label, labels[i]);
        if (i == 2) {
            lv_obj_set_style_text_font(label, &lv_font_montserrat_22, 0);
            lv_obj_remove_flag(label, LV_OBJ_FLAG_CLICKABLE);
        }
        lv_obj_center(label);
        lv_obj_add_event_cb(button, i == 2 ? cancel_callback : choose_callback, LV_EVENT_CLICKED,
                            reinterpret_cast<void *>(static_cast<uintptr_t>(i == 0 ? Command::Restart : Command::PowerOff)));
    }
    menu_visible.store(true);
    ESP_LOGI(TAG, "Power menu shown");
}

void screen_task(void *)
{
    uint32_t handled = 0;
    uint32_t lock_failures = 0;
    while (true) {
        vTaskDelay(pdMS_TO_TICKS(100));
        if (menu_pending.load() || command_error.load() != ESP_OK) {
            if (!bsp_display_lock(100)) continue;
            if (menu_pending.load()) {
                esp_err_t wake = ESP_OK;
                if (off.load()) wake = bsp_car_screen_set_enabled(true);
                if (wake == ESP_OK) {
                    off.store(false);
                    if (auto *touch = bsp_display_get_input_dev()) lv_indev_enable(touch, true);
                    show_dialog();
                    menu_pending.store(false);
                } else ESP_LOGE(TAG, "Wake for power menu failed: %s", esp_err_to_name(wake));
            }
            if (command_error.exchange(ESP_OK) != ESP_OK && dialog_status) {
                lv_label_set_text(dialog_status, "Power off failed. Try again.");
                lv_obj_remove_state(dialog, LV_STATE_DISABLED);
                lv_obj_add_flag(dialog, LV_OBJ_FLAG_CLICKABLE);
            }
            bsp_display_unlock();
        }
        const uint32_t requested = screen_requests.load();
        if (requested == handled) continue;
        if (((requested - handled) & 1U) == 0) { handled = requested; continue; }
        if (!bsp_display_lock(100)) {
            if (lock_failures++ % 25 == 0)
                ESP_LOGW(TAG, "Screen lock unavailable; hold PWR 16s for hardware emergency off");
            continue;
        }
        lock_failures = 0;
        const bool enable = off.load();
        esp_err_t result = bsp_car_screen_set_enabled(enable);
        if (result == ESP_OK) {
            off.store(!enable);
            lv_indev_t *touch = bsp_display_get_input_dev();
            if (touch) lv_indev_enable(touch, enable);
            if (enable) lv_obj_invalidate(lv_screen_active());
            ESP_LOGI(TAG, "Screen %s; current App retained", enable ? "ON" : "OFF");
        } else {
            ESP_LOGE(TAG, "Screen toggle failed: %s", esp_err_to_name(result));
            if (!enable) {
                // A failed DISP_OFF may follow a successful brightness=0 write.
                // Restore visibility instead of retaining an unintended black screen.
                const esp_err_t restore = bsp_car_screen_set_enabled(true);
                if (restore != ESP_OK) ESP_LOGE(TAG, "Restore screen failed: %s", esp_err_to_name(restore));
            }
        }
        bsp_display_unlock();
        handled = requested;
    }
}
}

bool screen_power_is_off() { return off.load(); }
bool screen_power_menu_is_open() { return menu_visible.load(); }

esp_err_t screen_power_start()
{
    if (started) return ESP_OK;
    auto bus = bsp_i2c_get_handle();
    if (!bus) return ESP_ERR_INVALID_STATE;
    const i2c_device_config_t config = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = 0x34,
        .scl_speed_hz = 400000,
    };
    esp_err_t result = i2c_master_bus_add_device(bus, &config, &pmu);
    if (result != ESP_OK) return result;
    uint8_t id = 0, enabled = 0;
    result = read(0x03, id);
    if (result == ESP_OK && id != 0x4a) result = ESP_ERR_NOT_SUPPORTED;
    uint8_t power_config = 0, timing = 0, common = 0;
    if (result == ESP_OK) result = read(0x22, power_config);
    if (result == ESP_OK) result = read(0x27, timing);
    // Actual power-on supports at most 2s. Hold 3s still powers on, possibly earlier.
    if (result == ESP_OK) result = write(0x27, (timing & ~0x03U) | 0x03U);
    // Don't cut power at the old 6s threshold while the selection dialog is open.
    if (result == ESP_OK) result = write(0x22, power_config & ~0x03U);
    if (result == ESP_OK) result = read(0x10, common);
    // Keep an independent 16s hardware off path for an unresponsive display/SoC.
    if (result == ESP_OK) result = write(0x10, (common & ~0x03U) | 0x04U);
    uint8_t verified_power = 0, verified_timing = 0, verified_common = 0;
    if (result == ESP_OK) result = read(0x22, verified_power);
    if (result == ESP_OK) result = read(0x27, verified_timing);
    if (result == ESP_OK) result = read(0x10, verified_common);
    if (result == ESP_OK && ((verified_power & 0x03U) != 0 || (verified_timing & 0x03U) != 0x03U || !(verified_common & 0x04U)))
        result = ESP_ERR_INVALID_RESPONSE;
    if (result == ESP_OK) result = read(0x41, enabled);
    if (result == ESP_OK) result = write(0x41, (enabled & ~power_key::LONG) | KEY_MASK);
    if (result == ESP_OK) result = write(0x49, KEY_MASK | power_key::LONG);
    if (result == ESP_OK && xTaskCreate(key_task, "pwr_keys", 4096, nullptr, 3, nullptr) != pdPASS)
        result = ESP_ERR_NO_MEM;
    if (result != ESP_OK) {
        i2c_master_bus_rm_device(pmu); pmu = nullptr;
        return result;
    }
    started = true;
    if (xTaskCreate(screen_task, "screen_pwr", 4096, nullptr, 1, nullptr) != pdPASS) {
        ESP_LOGE(TAG, "Screen/menu task unavailable; 16s hardware emergency off remains enabled");
        return ESP_ERR_NO_MEM;
    }
    ESP_LOGI(TAG, "AXP2101 PWR verified: hold 3s=menu; hardware on=2s; emergency off=16s; REG10=%02x REG22=%02x REG27=%02x",
             verified_common, verified_power, verified_timing);
    return ESP_OK;
}
