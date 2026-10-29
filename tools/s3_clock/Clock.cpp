/*
 * SPDX-FileCopyrightText: 2026 Waveshare
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include "Clock.hpp"

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <ctime>

#include "esp_brookesia.hpp"
#include "esp_lib_utils.h"
#include "rtc_service.h"
#include "system_status.hpp"

#ifdef ESP_UTILS_LOG_TAG
#undef ESP_UTILS_LOG_TAG
#endif
#define ESP_UTILS_LOG_TAG "BS:Clock"

extern "C" {
extern const uint8_t _binary_clock_frame_00_rgb565_start[];
extern const uint8_t _binary_clock_frame_01_rgb565_start[];
extern const uint8_t _binary_clock_frame_02_rgb565_start[];
extern const uint8_t _binary_clock_frame_03_rgb565_start[];
extern const uint8_t _binary_clock_frame_04_rgb565_start[];
extern const uint8_t _binary_clock_frame_05_rgb565_start[];
extern const uint8_t _binary_clock_frame_06_rgb565_start[];
extern const uint8_t _binary_clock_frame_07_rgb565_start[];
extern const uint8_t _binary_clock_frame_08_rgb565_start[];
extern const uint8_t _binary_clock_frame_09_rgb565_start[];
extern const uint8_t _binary_clock_frame_10_rgb565_start[];
extern const uint8_t _binary_clock_frame_11_rgb565_start[];
extern const uint8_t _binary_clock_frame_12_rgb565_start[];
extern const uint8_t _binary_clock_frame_13_rgb565_start[];
extern const uint8_t _binary_clock_frame_14_rgb565_start[];
extern const uint8_t _binary_clock_frame_15_rgb565_start[];
}

extern const lv_image_dsc_t clock_launcher_icon;

namespace esp_brookesia::apps {

namespace {

constexpr char APP_NAME[] = "Clock";
constexpr uint32_t UPDATE_PERIOD_MS = 1000;
constexpr uint32_t SLIDESHOW_PERIOD_MS = 100;
constexpr uint16_t SLIDESHOW_WIDTH = 312;
constexpr uint16_t SLIDESHOW_HEIGHT = 128;
constexpr uint32_t COLOR_BACKGROUND = 0x000000;
constexpr uint32_t COLOR_NEON = 0xB5FF32;
constexpr uint32_t COLOR_DARK_NEON = 0x668F24;
constexpr uint32_t COLOR_TIME = 0xFFFFFF;
constexpr uint32_t COLOR_ERROR = 0xFF9C54;
constexpr time_t MINIMUM_VALID_EPOCH = 1577836800; // 2020-01-01 UTC
constexpr const char *WEEKDAYS[] = {"SUN", "MON", "TUES", "WED", "THUR", "FRI", "SAT"};
const uint8_t *const SLIDESHOW_IMAGE_DATA[] = {
    _binary_clock_frame_00_rgb565_start,
    _binary_clock_frame_01_rgb565_start,
    _binary_clock_frame_02_rgb565_start,
    _binary_clock_frame_03_rgb565_start,
    _binary_clock_frame_04_rgb565_start,
    _binary_clock_frame_05_rgb565_start,
    _binary_clock_frame_06_rgb565_start,
    _binary_clock_frame_07_rgb565_start,
    _binary_clock_frame_08_rgb565_start,
    _binary_clock_frame_09_rgb565_start,
    _binary_clock_frame_10_rgb565_start,
    _binary_clock_frame_11_rgb565_start,
    _binary_clock_frame_12_rgb565_start,
    _binary_clock_frame_13_rgb565_start,
    _binary_clock_frame_14_rgb565_start,
    _binary_clock_frame_15_rgb565_start,
};
constexpr uint32_t SLIDESHOW_DATA_SIZE = SLIDESHOW_WIDTH * SLIDESHOW_HEIGHT * sizeof(uint16_t);

void makePassive(lv_obj_t *object)
{
    if (object == nullptr) return;
    lv_obj_remove_flag(object, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(object, LV_OBJ_FLAG_SCROLLABLE);
}

lv_obj_t *createLabel(lv_obj_t *parent, const lv_font_t *font, uint32_t color)
{
    lv_obj_t *label = lv_label_create(parent);
    if (label == nullptr) return nullptr;
    makePassive(label);
    lv_obj_set_style_text_font(label, font, LV_PART_MAIN);
    lv_obj_set_style_text_color(label, lv_color_hex(color), LV_PART_MAIN);
    lv_obj_set_style_text_align(label, LV_TEXT_ALIGN_CENTER, LV_PART_MAIN);
    return label;
}

lv_obj_t *createBlock(lv_obj_t *parent, uint32_t color, int radius = 0)
{
    lv_obj_t *block = lv_obj_create(parent);
    if (block == nullptr) return nullptr;
    makePassive(block);
    lv_obj_remove_style_all(block);
    lv_obj_set_style_bg_color(block, lv_color_hex(color), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(block, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_radius(block, radius, LV_PART_MAIN);
    return block;
}

void drawYearTrapezoid(lv_event_t *event)
{
    if (lv_event_get_code(event) != LV_EVENT_DRAW_MAIN_BEGIN) return;
    auto *object = static_cast<lv_obj_t *>(lv_event_get_target(event));
    lv_layer_t *layer = lv_event_get_layer(event);
    if (object == nullptr || layer == nullptr) return;

    lv_area_t area = {};
    lv_obj_get_coords(object, &area);
    const int32_t cut = std::max<int32_t>(1, lv_area_get_height(&area) / 2);
    const lv_point_precise_t top_left = {area.x1, area.y1};
    const lv_point_precise_t top_right = {area.x2 - cut, area.y1};
    const lv_point_precise_t bottom_right = {area.x2, area.y2};
    const lv_point_precise_t bottom_left = {area.x1 + cut, area.y2};

    lv_draw_triangle_dsc_t triangle;
    lv_draw_triangle_dsc_init(&triangle);
    triangle.color = lv_color_hex(COLOR_NEON);
    triangle.opa = LV_OPA_COVER;
    triangle.p[0] = top_left;
    triangle.p[1] = top_right;
    triangle.p[2] = bottom_left;
    lv_draw_triangle(layer, &triangle);
    triangle.p[0] = top_right;
    triangle.p[1] = bottom_right;
    triangle.p[2] = bottom_left;
    lv_draw_triangle(layer, &triangle);
}

void drawFilledTriangle(lv_layer_t *layer, const lv_point_precise_t &a,
                        const lv_point_precise_t &b, const lv_point_precise_t &c,
                        lv_color_t color)
{
    lv_draw_triangle_dsc_t triangle;
    lv_draw_triangle_dsc_init(&triangle);
    triangle.color = color;
    triangle.opa = LV_OPA_COVER;
    triangle.p[0] = a;
    triangle.p[1] = b;
    triangle.p[2] = c;
    lv_draw_triangle(layer, &triangle);
}

void drawBatteryBadge(lv_event_t *event)
{
    if (lv_event_get_code(event) != LV_EVENT_DRAW_MAIN_BEGIN) return;
    auto *object = static_cast<lv_obj_t *>(lv_event_get_target(event));
    auto *layer = lv_event_get_layer(event);
    if (object == nullptr || layer == nullptr) return;

    lv_area_t area = {};
    lv_obj_get_coords(object, &area);
    const int32_t width = lv_area_get_width(&area);
    const int32_t height = lv_area_get_height(&area);
    const lv_point_precise_t outline[] = {
        {area.x1 + 5, area.y1}, {area.x2, area.y1},
        {area.x2, area.y2}, {area.x2 - 5, area.y2},
        {area.x1 + width * 3 / 10, area.y2}, {area.x1, area.y1 + height / 4},
    };
    const lv_color_t badge_color = lv_obj_get_style_bg_color(object, LV_PART_MAIN);
    for (size_t i = 1; i + 1 < std::size(outline); ++i) {
        drawFilledTriangle(layer, outline[0], outline[i], outline[i + 1], badge_color);
    }

    // Draw a filled lightning glyph on every refresh, independent of charge state.
    const lv_point_precise_t bolt[] = {
        {area.x1 + width * 6 / 10, area.y1 + height / 8},
        {area.x1 + width * 3 / 10, area.y1 + height * 9 / 20},
        {area.x1 + width * 9 / 20, area.y1 + height * 9 / 20},
        {area.x1 + width * 7 / 20, area.y2 - height / 8},
        {area.x1 + width * 7 / 10, area.y1 + height * 9 / 20},
        {area.x1 + width / 2, area.y1 + height * 9 / 20},
    };
    const lv_color_t bolt_color = lv_color_hex(COLOR_BACKGROUND);
    drawFilledTriangle(layer, bolt[0], bolt[1], bolt[5], bolt_color);
    drawFilledTriangle(layer, bolt[1], bolt[2], bolt[5], bolt_color);
    drawFilledTriangle(layer, bolt[2], bolt[3], bolt[4], bolt_color);
    drawFilledTriangle(layer, bolt[2], bolt[4], bolt[5], bolt_color);
}

} // namespace

Clock *Clock::_instance = nullptr;

Clock *Clock::requestInstance(bool use_status_bar, bool use_navigation_bar)
{
    if (_instance == nullptr) _instance = new Clock(use_status_bar, use_navigation_bar);
    return _instance;
}

Clock::Clock(bool use_status_bar, bool use_navigation_bar)
    : App(APP_NAME, &clock_launcher_icon, true, use_status_bar, use_navigation_bar)
{
}

bool Clock::init()
{
    // rtc_service is the sole owner of the PCF85063A I2C handle.
    (void)rtc_service_init();
    return true;
}

bool Clock::deinit()
{
    releaseUi();
    return true;
}

bool Clock::run()
{
    _visual_area = getVisualArea();
    if (lv_area_get_width(&_visual_area) < 96 || lv_area_get_height(&_visual_area) < 96) {
        ESP_UTILS_LOGE("Visual area is too small");
        return false;
    }
    return createUi();
}

bool Clock::back()
{
    return notifyCoreClosed();
}

bool Clock::close()
{
    releaseUi();
    return true;
}

bool Clock::pause()
{
    if (_update_timer != nullptr) lv_timer_pause(_update_timer);
    if (_slideshow_timer != nullptr) lv_timer_pause(_slideshow_timer);
    return true;
}

bool Clock::resume()
{
    if (_update_timer != nullptr) {
        lv_timer_reset(_update_timer);
        lv_timer_resume(_update_timer);
    }
    if (_slideshow_timer != nullptr) {
        lv_timer_reset(_slideshow_timer);
        lv_timer_resume(_slideshow_timer);
    }
    updateUi();
    return true;
}

void Clock::createLine(size_t index, int x1, int y1, int x2, int y2, uint32_t color, int width)
{
    if (_screen == nullptr || index >= _lines.size()) return;
    lv_obj_t *line = lv_line_create(_screen);
    if (line == nullptr) return;
    makePassive(line);
    _line_points[index][0] = {static_cast<lv_coord_t>(x1), static_cast<lv_coord_t>(y1)};
    _line_points[index][1] = {static_cast<lv_coord_t>(x2), static_cast<lv_coord_t>(y2)};
    lv_line_set_points(line, _line_points[index].data(), 2);
    lv_obj_set_style_line_color(line, lv_color_hex(color), LV_PART_MAIN);
    lv_obj_set_style_line_width(line, width, LV_PART_MAIN);
    lv_obj_set_style_line_rounded(line, true, LV_PART_MAIN);
    lv_obj_move_background(line);
    _lines[index] = line;
}

bool Clock::createUi()
{
    _screen = lv_screen_active();
    ESP_UTILS_CHECK_NULL_RETURN(_screen, false, "Get active screen failed");
    makePassive(_screen);
    lv_obj_set_style_bg_opa(_screen, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_bg_color(_screen, lv_color_hex(COLOR_BACKGROUND), LV_PART_MAIN);

    _header_frame = lv_obj_create(_screen);
    ESP_UTILS_CHECK_NULL_RETURN(_header_frame, false, "Create header frame failed");
    makePassive(_header_frame);
    lv_obj_remove_style_all(_header_frame);
    lv_obj_set_style_bg_opa(_header_frame, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_border_color(_header_frame, lv_color_hex(COLOR_NEON), LV_PART_MAIN);
    lv_obj_set_style_border_width(_header_frame, 2, LV_PART_MAIN);
    lv_obj_set_style_radius(_header_frame, 10, LV_PART_MAIN);

    _slideshow_image = lv_image_create(_header_frame);
    if (_slideshow_image == nullptr) {
        ESP_UTILS_LOGE("Create clock slideshow image failed");
        return false;
    }
    makePassive(_slideshow_image);
    lv_obj_remove_style_all(_slideshow_image);
    for (size_t i = 0; i < _slideshow_frames.size(); ++i) {
        auto &frame = _slideshow_frames[i];
        frame.header.magic = LV_IMAGE_HEADER_MAGIC;
        frame.header.cf = LV_COLOR_FORMAT_RGB565;
        frame.header.flags = 0;
        frame.header.w = SLIDESHOW_WIDTH;
        frame.header.h = SLIDESHOW_HEIGHT;
        frame.header.stride = SLIDESHOW_WIDTH * sizeof(uint16_t);
        frame.data_size = SLIDESHOW_DATA_SIZE;
        frame.data = SLIDESHOW_IMAGE_DATA[i];
    }
    _slideshow_frame_index = 0;
    lv_image_set_src(_slideshow_image, &_slideshow_frames[_slideshow_frame_index]);
    lv_image_set_inner_align(_slideshow_image, LV_IMAGE_ALIGN_STRETCH);

    _battery_badge = createBlock(_screen, COLOR_NEON, 7);
    if (_battery_badge != nullptr) {
        lv_obj_set_style_bg_opa(_battery_badge, LV_OPA_TRANSP, LV_PART_MAIN);
        lv_obj_add_event_cb(_battery_badge, drawBatteryBadge, LV_EVENT_DRAW_MAIN_BEGIN, nullptr);
    }
    _battery_percent = createLabel(_screen, &lv_font_montserrat_28, COLOR_TIME);
    for (auto &bar : _battery_bars) bar = createBlock(_screen, COLOR_DARK_NEON);
    for (auto &tick : _minute_ticks) tick = createBlock(_screen, COLOR_NEON);

    _time_hour = createLabel(_screen, &clock_digits_font, COLOR_TIME);
    _time_minute = createLabel(_screen, &clock_minutes_font, COLOR_TIME);
    _colon_top = createBlock(_screen, COLOR_NEON, LV_RADIUS_CIRCLE);
    _colon_bottom = createBlock(_screen, COLOR_NEON, LV_RADIUS_CIRCLE);

    for (auto &weekday : _weekday_labels) {
        weekday = createLabel(_screen, &lv_font_montserrat_16, COLOR_BACKGROUND);
        if (weekday == nullptr) return false;
        lv_obj_set_style_bg_opa(weekday, LV_OPA_COVER, LV_PART_MAIN);
        lv_obj_set_style_bg_color(weekday, lv_color_hex(COLOR_DARK_NEON), LV_PART_MAIN);
        lv_obj_set_style_radius(weekday, 6, LV_PART_MAIN);
        lv_obj_set_style_text_font(weekday, &lv_font_montserrat_14, LV_PART_MAIN);
    }
    _year_tag = lv_obj_create(_screen);
    if (_year_tag != nullptr) {
        makePassive(_year_tag);
        lv_obj_remove_style_all(_year_tag);
        lv_obj_add_event_cb(_year_tag, drawYearTrapezoid, LV_EVENT_DRAW_MAIN_BEGIN, nullptr);
    }
    _year_label = createLabel(_screen, &lv_font_montserrat_28, COLOR_BACKGROUND);
    _month_label = createLabel(_screen, &lv_font_montserrat_36, COLOR_NEON);
    _day_label = createLabel(_screen, &lv_font_montserrat_36, COLOR_NEON);
    if (_year_tag == nullptr || _year_label == nullptr || _month_label == nullptr ||
            _day_label == nullptr ||
            _time_hour == nullptr || _time_minute == nullptr || _battery_badge == nullptr ||
            _battery_percent == nullptr || _colon_top == nullptr || _colon_bottom == nullptr) {
        ESP_UTILS_LOGE("Create clock labels failed");
        return false;
    }

    layoutUi();

    // Layer the decorative strokes after blocks and before text.
    const float scale = std::min(lv_area_get_width(&_visual_area) / 368.0f,
                                 lv_area_get_height(&_visual_area) / 448.0f);
    auto S = [scale](int value) { return std::max(1, static_cast<int>(value * scale + 0.5f)); };
    const int w = lv_area_get_width(&_visual_area);
    const int xoff = std::max(0, (w - S(368)) / 2);
    auto X = [xoff, S](int value) { return xoff + S(value); };
    size_t n = 0;
    // Double angular hour frame, with the darker inner echo from the reference.
    const int frame[][4] = {
        {12, 211, 37, 185}, {37, 185, 120, 185}, {120, 185, 145, 210},
        {18, 218, 43, 193}, {43, 193, 116, 193}, {116, 193, 139, 216},
        {12, 292, 37, 317}, {37, 317, 120, 317}, {120, 317, 145, 292},
        {18, 285, 43, 310}, {43, 310, 116, 310}, {116, 310, 139, 287},
    };
    for (size_t i = 0; i < 12; ++i) {
        createLine(n++, X(frame[i][0]), S(frame[i][1]), X(frame[i][2]), S(frame[i][3]),
                   (i < 3 || (i >= 6 && i < 9)) ? COLOR_NEON : COLOR_DARK_NEON, S(4));
    }
    // Leave a narrow black gap between the green chevron and the white divider.
    createLine(n++, X(150), S(215), X(164), S(222), COLOR_TIME, S(3));
    createLine(n++, X(164), S(222), X(353), S(222), COLOR_TIME, S(3));
    createLine(n++, X(178), S(292), X(353), S(292), COLOR_NEON, S(3));
    // Stepped year/date frame along the bottom edge.
    createLine(n++, X(26), S(361), X(158), S(361), COLOR_NEON, S(3));
    createLine(n++, X(158), S(361), X(180), S(415), COLOR_NEON, S(3));
    createLine(n++, X(180), S(415), X(342), S(417), COLOR_NEON, S(3));
    createLine(n++, X(268), S(376), X(248), S(406), COLOR_NEON, S(3));
    updateUi();
    _update_timer = lv_timer_create(updateTimerCallback, UPDATE_PERIOD_MS, this);
    if (_update_timer == nullptr) return false;
    _slideshow_timer = lv_timer_create(slideshowTimerCallback, SLIDESHOW_PERIOD_MS, this);
    if (_slideshow_timer == nullptr) {
        lv_timer_delete(_update_timer);
        _update_timer = nullptr;
        return false;
    }
    return true;
}

void Clock::layoutUi()
{
    if (_screen == nullptr) return;
    _visual_area = getVisualArea();
    const int width = lv_area_get_width(&_visual_area);
    const int height = lv_area_get_height(&_visual_area);
    const float scale = std::min(width / 368.0f, height / 448.0f);
    auto S = [scale](int value) { return std::max(1, static_cast<int>(value * scale + 0.5f)); };
    const int xoff = (width - S(368)) / 2;
    auto X = [xoff, S](int value) { return xoff + S(value); };
    auto set = [S, X](lv_obj_t *obj, int x, int y, int w, int h) {
        if (obj == nullptr) return;
        lv_obj_set_size(obj, S(w), S(h));
        lv_obj_set_pos(obj, X(x), S(y));
    };

    set(_header_frame, 26, 32, 316, 132);
    if (_slideshow_image != nullptr) {
        // Keep the image inside the rounded corners while retaining its source aspect ratio.
        lv_obj_set_size(_slideshow_image, S(292), S(120));
        lv_obj_set_pos(_slideshow_image, S(10), S(4));
    }
    set(_battery_badge, 160, 182, 40, 22);
    set(_battery_percent, 264, 178, 88, 34);
    for (size_t i = 0; i < _battery_bars.size(); ++i) set(_battery_bars[i], 204 + static_cast<int>(i) * 10, 182, 8, 22);
    // Center the 48px source glyphs between the top and bottom hour chevrons.
    set(_time_hour, 12, 227, 133, 48);
    // Match the wider two-digit spacing in the prototype while keeping the pair centered.
    lv_obj_set_style_text_letter_space(_time_hour, S(3), LV_PART_MAIN);
    // Keep the scaled 38px minute glyphs centered in the divider-to-rule area.
    set(_time_minute, 180, 238, 173, 38);
    set(_colon_top, 172, 235, 14, 14);
    set(_colon_bottom, 172, 263, 14, 14);
    for (size_t i = 0; i < _weekday_labels.size(); ++i) {
        set(_weekday_labels[i], 25 + static_cast<int>(i) * 46, 329, 42, 18);
    }
    for (size_t i = 0; i < _minute_ticks.size(); ++i) set(_minute_ticks[i], 178 + static_cast<int>(i) * 15, 301, 10, 15);
    set(_year_tag, 42, 374, 106, 44);
    set(_year_label, 44, 376, 102, 40);
    set(_month_label, 187, 374, 53, 44);
    set(_day_label, 278, 374, 68, 44);
}

void Clock::updateTimerCallback(lv_timer_t *timer)
{
    auto *app = static_cast<Clock *>(lv_timer_get_user_data(timer));
    if (app != nullptr) app->updateUi();
}

void Clock::slideshowTimerCallback(lv_timer_t *timer)
{
    auto *app = static_cast<Clock *>(lv_timer_get_user_data(timer));
    if (app != nullptr) app->advanceSlideshow();
}

void Clock::advanceSlideshow()
{
    if (_slideshow_image == nullptr || _slideshow_frames.empty()) return;
    _slideshow_frame_index = (_slideshow_frame_index + 1) % _slideshow_frames.size();
    lv_image_set_src(_slideshow_image, &_slideshow_frames[_slideshow_frame_index]);
}

void Clock::updateUi()
{
    if (_time_hour == nullptr || _time_minute == nullptr || _battery_percent == nullptr) return;

    rtc_service_status_t rtc_status = {};
    const bool rtc_ready = rtc_service_get_status(&rtc_status) == ESP_OK &&
                           rtc_status.initialized && rtc_status.time_valid;
    const time_t now = time(nullptr);
    struct tm local_time = {};
    const bool time_ready = now >= MINIMUM_VALID_EPOCH && localtime_r(&now, &local_time) != nullptr;

    if (time_ready) {
        char hour[4] = {};
        char minute[4] = {};
        char year[8] = {};
        char month[4] = {};
        char day[4] = {};
        std::snprintf(hour, sizeof(hour), "%02u", static_cast<unsigned int>(local_time.tm_hour));
        std::snprintf(minute, sizeof(minute), "%02u", static_cast<unsigned int>(local_time.tm_min));
        std::snprintf(year, sizeof(year), "%04u", static_cast<unsigned int>(local_time.tm_year + 1900));
        std::snprintf(month, sizeof(month), "%02u", static_cast<unsigned int>(local_time.tm_mon + 1));
        std::snprintf(day, sizeof(day), "%02u", static_cast<unsigned int>(local_time.tm_mday));
        lv_label_set_text(_time_hour, hour);
        lv_label_set_text(_time_minute, minute);
        lv_label_set_text(_year_label, year);
        lv_label_set_text(_month_label, month);
        lv_label_set_text(_day_label, day);
        const bool rtc_date_matches = rtc_ready &&
                                      rtc_status.time.year == local_time.tm_year + 1900 &&
                                      rtc_status.time.month == local_time.tm_mon + 1 &&
                                      rtc_status.time.day == local_time.tm_mday &&
                                      rtc_status.time.weekday <= 6;
        const int shown_weekday = rtc_date_matches ? rtc_status.time.weekday : local_time.tm_wday;
        for (size_t i = 0; i < _weekday_labels.size(); ++i) {
            const bool today = i == static_cast<size_t>(shown_weekday);
            lv_label_set_text(_weekday_labels[i], WEEKDAYS[i]);
            lv_obj_set_style_bg_color(_weekday_labels[i],
                                      lv_color_hex(today ? COLOR_NEON : COLOR_DARK_NEON), LV_PART_MAIN);
            lv_obj_set_style_text_color(_weekday_labels[i], lv_color_hex(COLOR_BACKGROUND), LV_PART_MAIN);
            lv_obj_set_style_border_width(_weekday_labels[i], 0, LV_PART_MAIN);
            lv_obj_set_style_shadow_width(_weekday_labels[i], 0, LV_PART_MAIN);
            lv_obj_set_style_pad_top(_weekday_labels[i], 0, LV_PART_MAIN);
        }
    } else {
        lv_label_set_text(_time_hour, "--");
        lv_label_set_text(_time_minute, "--");
        lv_label_set_text(_year_label, "----");
        lv_label_set_text(_month_label, "--");
        lv_label_set_text(_day_label, "--");
    }

    brookesia::system_status::Snapshot snapshot = {};
    const bool have_snapshot = brookesia::system_status::get_snapshot(snapshot);
    const bool battery_valid = have_snapshot && snapshot.battery_valid && snapshot.battery_present &&
                               snapshot.battery_percent >= 0 && snapshot.battery_percent <= 100;
    if (battery_valid) {
        char percent[8] = {};
        std::snprintf(percent, sizeof(percent), "%d %%", snapshot.battery_percent);
        lv_label_set_text(_battery_percent, percent);
        lv_obj_set_style_text_color(_battery_percent, lv_color_hex(COLOR_TIME), LV_PART_MAIN);
        const int active_bars = std::min(6, (snapshot.battery_percent * 6 + 99) / 100);
        for (size_t i = 0; i < _battery_bars.size(); ++i) {
            lv_obj_set_style_bg_color(_battery_bars[i],
                                      lv_color_hex(static_cast<int>(i) < active_bars ? COLOR_NEON : COLOR_DARK_NEON),
                                      LV_PART_MAIN);
        }
        lv_obj_set_style_bg_color(_battery_badge,
                                  lv_color_hex(active_bars > 0 || snapshot.charging ? COLOR_NEON : COLOR_DARK_NEON),
                                  LV_PART_MAIN);
    } else {
        lv_label_set_text(_battery_percent, "-- %");
        lv_obj_set_style_text_color(_battery_percent, lv_color_hex(COLOR_DARK_NEON), LV_PART_MAIN);
        for (auto *bar : _battery_bars) {
            if (bar != nullptr) lv_obj_set_style_bg_color(bar, lv_color_hex(COLOR_DARK_NEON), LV_PART_MAIN);
        }
        lv_obj_set_style_bg_color(_battery_badge, lv_color_hex(COLOR_DARK_NEON), LV_PART_MAIN);
    }

    (void)rtc_ready; // The face shows device time and does not add diagnostic copy.
}

void Clock::releaseUi()
{
    if (_slideshow_timer != nullptr) {
        lv_timer_delete(_slideshow_timer);
        _slideshow_timer = nullptr;
    }
    if (_update_timer != nullptr) {
        lv_timer_delete(_update_timer);
        _update_timer = nullptr;
    }
    _screen = nullptr;
    _header_frame = nullptr;
    _slideshow_image = nullptr;
    _slideshow_frame_index = 0;
    _time_hour = nullptr;
    _time_minute = nullptr;
    _colon_top = nullptr;
    _colon_bottom = nullptr;
    _battery_badge = nullptr;
    _battery_percent = nullptr;
    _battery_bars.fill(nullptr);
    _minute_ticks.fill(nullptr);
    _weekday_labels.fill(nullptr);
    _year_label = nullptr;
    _year_tag = nullptr;
    _month_label = nullptr;
    _day_label = nullptr;
    _lines.fill(nullptr);
}

} // namespace esp_brookesia::apps
