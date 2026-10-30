/*
 * SPDX-FileCopyrightText: 2026 Waveshare
 *
 * SPDX-License-Identifier: Apache-2.0
 */
#pragma once

#include <array>
#include "ClockAnimationConfig.hpp"

#include "lvgl.h"
#include "systems/phone/esp_brookesia_phone_app.hpp"

namespace esp_brookesia::apps {

extern "C" const lv_font_t clock_digits_font;
extern "C" const lv_font_t clock_minutes_font;

class Clock final : public systems::phone::App {
public:
    static Clock *requestInstance(bool use_status_bar = false, bool use_navigation_bar = false);
    ~Clock() override = default;

    using systems::phone::App::endRecordResource;
    using systems::phone::App::startRecordResource;

protected:
    Clock(bool use_status_bar, bool use_navigation_bar);

    bool init() override;
    bool deinit() override;
    bool run() override;
    bool back() override;
    bool close() override;
    bool pause() override;
    bool resume() override;

private:
    static constexpr size_t LINE_COUNT = 19;
    static constexpr size_t SLIDESHOW_FRAME_COUNT = clock_animation::FRAME_COUNT;
    static Clock *_instance;
    static void updateTimerCallback(lv_timer_t *timer);
    static void slideshowTimerCallback(lv_timer_t *timer);

    bool createUi();
    void updateUi();
    void advanceSlideshow();
    void releaseUi();
    void layoutUi();
    void createLine(size_t index, int x1, int y1, int x2, int y2, uint32_t color, int width);

    lv_area_t _visual_area = {};
    lv_obj_t *_screen = nullptr;
    lv_obj_t *_header_frame = nullptr;
    lv_obj_t *_slideshow_image = nullptr;
    lv_obj_t *_time_hour = nullptr;
    lv_obj_t *_time_minute = nullptr;
    lv_obj_t *_colon_top = nullptr;
    lv_obj_t *_colon_bottom = nullptr;
    lv_obj_t *_battery_badge = nullptr;
    lv_obj_t *_battery_percent = nullptr;
    std::array<lv_obj_t *, 6> _battery_bars = {};
    std::array<lv_obj_t *, 11> _minute_ticks = {};
    std::array<lv_obj_t *, 7> _weekday_labels = {};
    lv_obj_t *_year_tag = nullptr;
    lv_obj_t *_year_label = nullptr;
    lv_obj_t *_month_label = nullptr;
    lv_obj_t *_day_label = nullptr;
    std::array<lv_obj_t *, LINE_COUNT> _lines = {};
    std::array<std::array<lv_point_precise_t, 2>, LINE_COUNT> _line_points = {};
    lv_timer_t *_update_timer = nullptr;
    lv_timer_t *_slideshow_timer = nullptr;
    size_t _slideshow_frame_index = 0;
    std::array<lv_image_dsc_t, SLIDESHOW_FRAME_COUNT> _slideshow_frames = {};
};

} // namespace esp_brookesia::apps
