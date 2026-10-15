#include "TimePage.hpp"
#include "SettingsUI.hpp"
#include "../Settings.hpp"
#include "rtc_service.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <algorithm>
#include <cstdio>
#include <ctime>
#include <new>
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
struct SaveRequest {
    TimePage *page;
    int year, month, day, weekday, hour, minute;
};

bool leap(int year) { return year % 4 == 0 && (year % 100 != 0 || year % 400 == 0); }
int month_days(int year, int month)
{
    static constexpr int days[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    return month == 2 && leap(year) ? 29 : days[month - 1];
}

std::string number_options(int first, int count, int digits)
{
    std::string options;
    for (int i = 0; i < count; ++i) {
        char value[8];
        snprintf(value, sizeof(value), digits == 4 ? "%04d" : "%02d", first + i);
        if (i) options += '\n';
        options += value;
    }
    return options;
}

lv_obj_t *make_roller(lv_obj_t *parent, const char *options, int selected, int x, int width)
{
    auto *roller = lv_roller_create(parent);
    lv_roller_set_options(roller, options, LV_ROLLER_MODE_INFINITE);
    lv_obj_set_width(roller, width);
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
    lv_obj_remove_flag(roller, LV_OBJ_FLAG_SCROLL_CHAIN_VER);
    return roller;
}

void make_title(lv_obj_t *parent, const char *value, int x)
{
    auto *title = lv_label_create(parent);
    lv_label_set_text(title, value);
    lv_obj_set_style_text_font(title, &lv_font_montserrat_22, 0);
    lv_obj_set_style_text_color(title, lv_color_hex(settings_ui::COLOR_SECONDARY_TEXT), 0);
    lv_obj_align(title, LV_ALIGN_TOP_MID, x, 94);
}
}

bool TimePage::run()
{
    close();
    lv_obj_clean(lv_scr_act());
    page_root = settings_ui::create_page(lv_scr_act());
    const time_t now = time(nullptr);
    struct tm current = {};
    localtime_r(&now, &current);
    selected_year = std::clamp(current.tm_year + 1900, 2026, 2069);
    selected_month = (current.tm_year + 1900 < 2026) ? 1 : current.tm_mon + 1;
    selected_day = (current.tm_year + 1900 < 2026) ? 1 :
                   std::min(current.tm_mday, month_days(selected_year, selected_month));
    selected_weekday = current.tm_wday;
    rtc_service_status_t rtc_status = {};
    if (rtc_service_get_status(&rtc_status) == ESP_OK && rtc_status.time_valid &&
            rtc_status.time.year == selected_year &&
            rtc_status.time.month == selected_month && rtc_status.time.day == selected_day &&
            rtc_status.time.weekday <= 6)
        selected_weekday = rtc_status.time.weekday;
    selected_hour = current.tm_hour;
    selected_minute = current.tm_min;
    step = 0;
    show_step();
    save_timer = lv_timer_create(save_timer_cb, 50, this);
    if (!save_timer) {
        lv_obj_add_state(action_button, LV_STATE_DISABLED);
        lv_label_set_text(message, "Time settings unavailable. Please reopen.");
        return false;
    }
    if (save_busy.load()) show_saving(true);
    ESP_LOGI("TimePage", "Opened: %04d-%02d-%02d weekday=%d %02d:%02d",
             selected_year, selected_month, selected_day, selected_weekday,
             selected_hour, selected_minute);
    return true;
}

void TimePage::show_step()
{
    lv_obj_clean(page_root);
    year = month = day = weekday = hour = minute = nullptr;
    action_button = action_label = message = nullptr;
    settings_ui::create_header(page_root, "Time", header_back_cb);
    if (step == 0) {
        make_title(page_root, "Year", -112);
        make_title(page_root, "Month", 0);
        make_title(page_root, "Day", 112);
        auto years = number_options(2026, 44, 4);
        auto months = number_options(1, 12, 2);
        auto days = number_options(1, month_days(selected_year, selected_month), 2);
        year = make_roller(page_root, years.c_str(), selected_year - 2026, -112, 104);
        month = make_roller(page_root, months.c_str(), selected_month - 1, 0, 100);
        day = make_roller(page_root, days.c_str(), selected_day - 1, 112, 100);
        lv_obj_add_event_cb(year, date_changed_cb, LV_EVENT_VALUE_CHANGED, this);
        lv_obj_add_event_cb(month, date_changed_cb, LV_EVENT_VALUE_CHANGED, this);
    } else if (step == 1) {
        make_title(page_root, "Weekday", 0);
        weekday = make_roller(page_root, "Sunday\nMonday\nTuesday\nWednesday\nThursday\nFriday\nSaturday",
                              selected_weekday, 0, 230);
    } else {
        make_title(page_root, "Hour", -74);
        make_title(page_root, "Minute", 74);
        auto hours = number_options(0, 24, 2);
        auto minutes = number_options(0, 60, 2);
        hour = make_roller(page_root, hours.c_str(), selected_hour, -74, 112);
        minute = make_roller(page_root, minutes.c_str(), selected_minute, 74, 112);
        auto *colon = lv_label_create(page_root);
        lv_label_set_text(colon, ":");
        lv_obj_set_style_text_font(colon, &lv_font_montserrat_30, 0);
        lv_obj_set_style_text_color(colon, lv_color_white(), 0);
        lv_obj_align(colon, LV_ALIGN_TOP_MID, 0, 187);
    }
    action_button = lv_button_create(page_root);
    lv_obj_set_size(action_button, 240, 60);
    lv_obj_align(action_button, LV_ALIGN_BOTTOM_MID, 0, -82);
    lv_obj_set_style_bg_color(action_button, lv_color_hex(0x164B68), 0);
    lv_obj_add_event_cb(action_button, next_cb, LV_EVENT_CLICKED, this);
    action_label = lv_label_create(action_button);
    lv_label_set_text(action_label, step == 2 ? "Save" : "Confirm");
    lv_obj_set_style_text_font(action_label, &lv_font_montserrat_26, 0);
    lv_obj_center(action_label);
    message = lv_label_create(page_root);
    lv_obj_set_width(message, lv_pct(90));
    lv_obj_set_style_text_align(message, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_font(message, &lv_font_montserrat_16, 0);
    lv_obj_set_style_text_color(message, lv_color_hex(settings_ui::COLOR_SECONDARY_TEXT), 0);
    lv_label_set_text(message, step == 2 ?
                      "Swipe up/down to select\nWi-Fi may sync time automatically" :
                      "Swipe up/down to select");
    lv_obj_align(message, LV_ALIGN_BOTTOM_MID, 0, -36);
}

void TimePage::update_days()
{
    const int y = 2026 + lv_roller_get_selected(year);
    const int m = 1 + lv_roller_get_selected(month);
    const int previous = 1 + lv_roller_get_selected(day);
    auto options = number_options(1, month_days(y, m), 2);
    lv_roller_set_options(day, options.c_str(), LV_ROLLER_MODE_INFINITE);
    lv_roller_set_selected(day, std::min(previous, month_days(y, m)) - 1, LV_ANIM_OFF);
}

void TimePage::date_changed_cb(lv_event_t *e)
{
    static_cast<TimePage *>(lv_event_get_user_data(e))->update_days();
}

void TimePage::capture_step()
{
    if (step == 0) {
        selected_year = 2026 + lv_roller_get_selected(year);
        selected_month = 1 + lv_roller_get_selected(month);
        selected_day = 1 + lv_roller_get_selected(day);
    } else if (step == 1) {
        selected_weekday = lv_roller_get_selected(weekday);
    } else {
        selected_hour = lv_roller_get_selected(hour);
        selected_minute = lv_roller_get_selected(minute);
    }
}

void TimePage::next_cb(lv_event_t *e)
{
    auto *self = static_cast<TimePage *>(lv_event_get_user_data(e));
    if (self->save_busy.load()) return;
    const int previous_year = self->selected_year;
    const int previous_month = self->selected_month;
    const int previous_day = self->selected_day;
    self->capture_step();
    if (self->step == 0 &&
            (self->selected_year != previous_year || self->selected_month != previous_month ||
             self->selected_day != previous_day)) {
        struct tm selected_date = {};
        selected_date.tm_year = self->selected_year - 1900;
        selected_date.tm_mon = self->selected_month - 1;
        selected_date.tm_mday = self->selected_day;
        selected_date.tm_hour = 12;
        selected_date.tm_isdst = -1;
        if (mktime(&selected_date) != (time_t)-1)
            self->selected_weekday = selected_date.tm_wday;
    }
    if (self->step < 2) {
        ++self->step;
        lv_obj_add_state(self->action_button, LV_STATE_DISABLED);
        lv_async_call(show_step_async, self);
        return;
    }
    if (self->save_busy.exchange(true)) return;
    self->save_generation = self->page_generation;
    self->save_done.store(false);
    self->show_saving(true);
    auto *request = new (std::nothrow) SaveRequest{
        self, self->selected_year, self->selected_month, self->selected_day,
        self->selected_weekday, self->selected_hour, self->selected_minute};
    if (!request || xTaskCreate(save_worker, "time_save", 4096, request, 3, nullptr) != pdPASS) {
        delete request;
        self->save_busy.store(false);
        self->show_saving(false);
        lv_label_set_text(self->message, "Save failed. Please try again.");
        ESP_LOGE("TimePage", "Could not start save worker");
    }
}

void TimePage::show_saving(bool saving)
{
    for (auto *object : {year, month, day, weekday, hour, minute, action_button}) {
        if (!object) continue;
        if (saving) lv_obj_add_state(object, LV_STATE_DISABLED);
        else lv_obj_remove_state(object, LV_STATE_DISABLED);
    }
    lv_label_set_text(action_label, saving ? "Saving..." : (step == 2 ? "Save" : "Confirm"));
    lv_label_set_text(message, saving ? "Saving time..." :
                      "Swipe up/down to select\nWi-Fi may sync time automatically");
}

void TimePage::save_worker(void *arg)
{
    auto *request = static_cast<SaveRequest *>(arg);
    auto *self = request->page;
    const int64_t started = esp_timer_get_time();
    self->save_result = rtc_service_set_date_time(request->year, request->month,
                                                   request->day, request->weekday,
                                                   request->hour, request->minute);
    ESP_LOGI("TimePage", "Save worker: %04d-%02d-%02d weekday=%d %02d:%02d result=%s total_ms=%lld",
             request->year, request->month, request->day, request->weekday,
             request->hour, request->minute, esp_err_to_name(self->save_result),
             (long long)((esp_timer_get_time() - started) / 1000));
    delete request;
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
        // A previous page's save completed after this page was reopened.
        // Refresh all selected values without navigating the new page away.
        const time_t now = time(nullptr);
        struct tm current = {};
        localtime_r(&now, &current);
        self->selected_year = std::clamp(current.tm_year + 1900, 2026, 2069);
        self->selected_month = current.tm_mon + 1;
        self->selected_day = current.tm_mday;
        self->selected_weekday = current.tm_wday;
        self->selected_hour = current.tm_hour;
        self->selected_minute = current.tm_min;
        self->step = 0;
        self->show_step();
        lv_label_set_text(self->message, "Time saved");
    }
}

void TimePage::header_back_cb(lv_event_t *e)
{
    static_cast<void>(e);
    TimePage::requestInstance()->back();
}

void TimePage::show_step_async(void *arg)
{
    auto *self = static_cast<TimePage *>(arg);
    if (self->page_root) self->show_step();
}

bool TimePage::back()
{
    if (!save_busy.load() && step > 0) {
        capture_step();
        --step;
        lv_obj_add_state(action_button, LV_STATE_DISABLED);
        lv_async_call(show_step_async, this);
    } else {
        lv_async_call(return_to_settings, nullptr);
    }
    return true;
}

bool TimePage::close()
{
    ++page_generation;
    if (save_timer) lv_timer_delete(save_timer);
    save_timer = nullptr;
    if (page_root) lv_obj_delete(page_root);
    page_root = year = month = day = weekday = hour = minute = message = nullptr;
    action_button = action_label = nullptr;
    return true;
}
}
