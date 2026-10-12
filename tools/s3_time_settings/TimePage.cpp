#include "TimePage.hpp"
#include "SettingsUI.hpp"
#include "../Settings.hpp"
#include "rtc_service.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <cstdio>
#include <ctime>
#include <string>

namespace esp_brookesia::apps {
TimePage *TimePage::_instance = nullptr;
TimePage *TimePage::requestInstance(bool status, bool navigation)
{
    if (!_instance) _instance = new TimePage(status, navigation);
    return _instance;
}
TimePage::TimePage(bool status, bool navigation)
    : App("Time", nullptr, true, status, navigation) {}

namespace {
void return_to_settings(void *) { Settings::requestInstance()->showRootPage(); }
lv_obj_t *make_roller(lv_obj_t *parent, int count, int selected, int x)
{
    std::string options;
    for (int i = 0; i < count; ++i) {
        char value[4];
        snprintf(value, sizeof(value), "%02d", i);
        if (i) options += '\n';
        options += value;
    }
    auto *roller = lv_roller_create(parent);
    lv_roller_set_options(roller, options.c_str(), LV_ROLLER_MODE_INFINITE);
    lv_obj_set_width(roller, 112);
    lv_obj_set_style_text_font(roller, &lv_font_montserrat_30, LV_PART_MAIN);
    lv_obj_set_style_text_line_space(roller, 14, LV_PART_MAIN);
    lv_obj_set_style_text_color(roller, lv_color_hex(0xA7A7AD), LV_PART_MAIN);
    lv_obj_set_style_bg_color(roller, lv_color_hex(0x242426), LV_PART_MAIN);
    lv_obj_set_style_border_width(roller, 0, LV_PART_MAIN);
    lv_obj_set_style_radius(roller, 12, LV_PART_MAIN);
    lv_obj_set_style_bg_color(roller, lv_color_hex(0x164B68), LV_PART_SELECTED);
    lv_obj_set_style_text_color(roller, lv_color_white(), LV_PART_SELECTED);
    lv_obj_set_style_text_font(roller, &lv_font_montserrat_30, LV_PART_SELECTED);
    lv_roller_set_visible_row_count(roller, 3);
    lv_obj_align(roller, LV_ALIGN_TOP_MID, x, 130);
    lv_roller_set_selected(roller, selected, LV_ANIM_OFF);
    // Only the roller consumes a vertical drag; it must not scroll its parent.
    lv_obj_remove_flag(roller, LV_OBJ_FLAG_SCROLL_CHAIN_VER);
    return roller;
}
}

bool TimePage::run()
{
    close();
    lv_obj_clean(lv_scr_act());
    page_root = settings_ui::create_page(lv_scr_act());
    settings_ui::create_header(page_root, "Time", [](lv_event_t *) {
        lv_async_call(return_to_settings, nullptr);
    });
    const time_t now = time(nullptr);
    struct tm current = {};
    localtime_r(&now, &current);
    for (int i = 0; i < 2; ++i) {
        auto *title = lv_label_create(page_root);
        lv_label_set_text(title, i ? "Minute" : "Hour");
        lv_obj_set_style_text_font(title, &lv_font_montserrat_22, 0);
        lv_obj_set_style_text_color(title, lv_color_hex(settings_ui::COLOR_SECONDARY_TEXT), 0);
        lv_obj_align(title, LV_ALIGN_TOP_MID, i ? 74 : -74, 94);
    }
    hour = make_roller(page_root, 24, current.tm_hour, -74);
    minute = make_roller(page_root, 60, current.tm_min, 74);
    auto *colon = lv_label_create(page_root);
    lv_label_set_text(colon, ":");
    lv_obj_set_style_text_font(colon, &lv_font_montserrat_30, 0);
    lv_obj_set_style_text_color(colon, lv_color_white(), 0);
    lv_obj_align(colon, LV_ALIGN_TOP_MID, 0, 187);

    auto *save = lv_button_create(page_root);
    save_button = save;
    lv_obj_set_size(save, 240, 60);
    lv_obj_align(save, LV_ALIGN_BOTTOM_MID, 0, -58);
    lv_obj_set_style_bg_color(save, lv_color_hex(0x164B68), 0);
    lv_obj_add_event_cb(save, save_cb, LV_EVENT_CLICKED, this);
    auto *label = lv_label_create(save);
    save_label = label;
    lv_label_set_text(label, "Save");
    lv_obj_set_style_text_font(label, &lv_font_montserrat_26, 0);
    lv_obj_center(label);
    message = lv_label_create(page_root);
    lv_obj_set_width(message, lv_pct(90));
    lv_obj_set_style_text_align(message, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_font(message, &lv_font_montserrat_16, 0);
    lv_obj_set_style_text_color(message, lv_color_hex(settings_ui::COLOR_SECONDARY_TEXT), 0);
    lv_label_set_text(message, "Swipe up/down to select\nWi-Fi may sync time automatically");
    lv_obj_align(message, LV_ALIGN_BOTTOM_MID, 0, -12);
    save_timer = lv_timer_create(save_timer_cb, 50, this);
    if (!save_timer) {
        lv_obj_add_state(save_button, LV_STATE_DISABLED);
        lv_label_set_text(message, "Time settings unavailable. Please reopen.");
        return false;
    }
    if (save_busy.load()) show_saving(true);
    ESP_LOGI("TimePage", "Opened: %02d:%02d; hour/minute rollers", current.tm_hour, current.tm_min);
    return true;
}

void TimePage::save_cb(lv_event_t *e)
{
    auto *self = static_cast<TimePage *>(lv_event_get_user_data(e));
    if (self->save_busy.exchange(true)) return;
    self->selected_hour = lv_roller_get_selected(self->hour);
    self->selected_minute = lv_roller_get_selected(self->minute);
    self->save_generation = self->page_generation;
    self->save_done.store(false);
    self->show_saving(true);
    // The worker owns no LVGL objects and never waits for the GUI lock.
    if (xTaskCreate(save_worker, "time_save", 4096, self, 3, nullptr) != pdPASS) {
        self->save_busy.store(false);
        self->show_saving(false);
        lv_label_set_text(self->message, "Save failed. Please try again.");
        ESP_LOGE("TimePage", "Could not start save worker");
    }
}

void TimePage::show_saving(bool saving)
{
    for (auto *object : {hour, minute, save_button}) {
        if (saving) lv_obj_add_state(object, LV_STATE_DISABLED);
        else lv_obj_remove_state(object, LV_STATE_DISABLED);
    }
    lv_label_set_text(save_label, saving ? "Saving..." : "Save");
    lv_label_set_text(message, saving ? "Saving time..." :
                      "Swipe up/down to select\nWi-Fi may sync time automatically");
}

void TimePage::save_worker(void *arg)
{
    auto *self = static_cast<TimePage *>(arg);
    const int64_t started = esp_timer_get_time();
    self->save_result = rtc_service_set_hour_minute(self->selected_hour, self->selected_minute);
    ESP_LOGI("TimePage", "Save worker: %02d:%02d result=%s total_ms=%lld",
             self->selected_hour, self->selected_minute, esp_err_to_name(self->save_result),
             (long long)((esp_timer_get_time() - started) / 1000));
    // Release/acquire publishes the result before the GUI consumes it.
    self->save_done.store(true);
    vTaskDelete(nullptr);
}

void TimePage::save_timer_cb(lv_timer_t *timer)
{
    auto *self = static_cast<TimePage *>(lv_timer_get_user_data(timer));
    if (!self->save_done.exchange(false)) return;
    self->save_busy.store(false);
    self->show_saving(false);
    if (self->save_result != ESP_OK) {
        lv_label_set_text(self->message, "Save failed. Please try again.");
        return;
    }
    if (self->save_generation == self->page_generation) {
        lv_async_call(return_to_settings, nullptr);
    } else {
        // The user left and reopened while saving. Refresh this new page, and
        // do not let completion of the old request navigate it away.
        const time_t now = time(nullptr);
        struct tm current = {};
        localtime_r(&now, &current);
        lv_roller_set_selected(self->hour, current.tm_hour, LV_ANIM_OFF);
        lv_roller_set_selected(self->minute, current.tm_min, LV_ANIM_OFF);
        lv_label_set_text(self->message, "Time saved");
    }
}
bool TimePage::back() { lv_async_call(return_to_settings, nullptr); return true; }
bool TimePage::close()
{
    ++page_generation;
    if (save_timer) lv_timer_delete(save_timer);
    save_timer = nullptr;
    if (page_root) lv_obj_delete(page_root);
    page_root = hour = minute = message = nullptr;
    save_button = save_label = nullptr;
    return true;
}
}
