#include "runtime.hpp"
#include "material.hpp"
#include "lvgl.h"
#include <cmath>
#include <cstdio>
#include <cstdint>

namespace app {
namespace {
constexpr uint32_t background = 0x090d12, muted = 0x83919f, accent = 0x68e3b6;
enum class Page { Model, Menu, Dashboard, Editor, Network };
Page page = Page::Model;
lv_obj_t *pages[5];
lv_obj_t *rpm_label, *speed_label, *temperature, *status, *target_label;
lv_obj_t *digits[4], *digit_values[4], *editor_current, *editor_hint, *network_address;
lv_obj_t *cells[obd::kGaugeCells], *effect;
lv_obj_t *model_lines[12], *dash_lines[12], *mode_button;
lv_obj_t *model_image = nullptr, *dashboard_image = nullptr;
lv_point_precise_t model_points[12][2], dash_points[12][2];
View view;
bool automatic = true, holding = false, moved = false, consumed = false;
lv_point_t pressed;
obd::Millis pressed_at = 0, frame_at = 0, model_at = 0;
unsigned frame = 0;
float model_angle = 0;

lv_obj_t *label(lv_obj_t *parent, const char *text, int x, int y,
                const lv_font_t *font = &lv_font_montserrat_16, uint32_t color = 0xffffff) {
    auto *obj = lv_label_create(parent);
    lv_label_set_text(obj, text);
    lv_obj_set_style_text_font(obj, font, 0);
    lv_obj_set_style_text_color(obj, lv_color_hex(color), 0);
    lv_obj_align(obj, LV_ALIGN_TOP_MID, x, y);
    return obj;
}
void show(Page next) {
    if (page == Page::Editor && view.editing && next != Page::Editor) return;
    page = next;
    for (unsigned i = 0; i < 5; ++i) {
        if (i == static_cast<unsigned>(page)) lv_obj_remove_flag(pages[i], LV_OBJ_FLAG_HIDDEN);
        else lv_obj_add_flag(pages[i], LV_OBJ_FLAG_HIDDEN);
    }
    holding = false;
}
void navigate(lv_event_t *event) {
    const auto destination = static_cast<Page>(reinterpret_cast<uintptr_t>(lv_event_get_user_data(event)));
    show(destination);
}
lv_obj_t *button(lv_obj_t *parent, const char *text, int x, int y, int width, Page destination) {
    auto *obj = lv_button_create(parent);
    lv_obj_set_size(obj, width, 48);
    lv_obj_align(obj, LV_ALIGN_TOP_MID, x, y);
    lv_obj_set_style_bg_color(obj, lv_color_hex(0x202b36), 0);
    auto *caption = lv_label_create(obj);
    lv_label_set_text(caption, text); lv_obj_center(caption);
    lv_obj_add_event_cb(obj, navigate, LV_EVENT_CLICKED,
                       reinterpret_cast<void *>(static_cast<uintptr_t>(destination)));
    return obj;
}
void send(Action action, int value = 0) {
    Command cmd; cmd.action = action; cmd.value = value;
    if (!post(cmd) && page == Page::Editor) lv_label_set_text(editor_hint, "Busy. Try again.");
}
void touch(lv_event_t *event) {
    auto *input = lv_indev_active();
    if (!input) return;
    lv_point_t point;
    lv_indev_get_point(input, &point);
    switch (lv_event_get_code(event)) {
    case LV_EVENT_PRESSED:
        pressed = point; pressed_at = now();
        holding = true; moved = consumed = false;
        if (page == Page::Editor && point.x >= 73 && point.x < 393 && point.y >= 192 && point.y < 280)
            send(Action::SelectDigit, (point.x - 73) / 80);
        break;
    case LV_EVENT_PRESSING:
        if (std::abs(point.x - pressed.x) > 16 || std::abs(point.y - pressed.y) > 16) moved = true;
        if (page == Page::Model && !automatic && holding) {
            model_angle += (point.x - pressed.x) * 0.015f;
            pressed = point;
        }
        break;
    case LV_EVENT_RELEASED:
        if (page == Page::Editor && holding && !consumed && std::abs(point.y - pressed.y) >= 24)
            send(Action::AdjustDigit, point.y < pressed.y ? 1 : -1);
        holding = false;
        break;
    case LV_EVENT_PRESS_LOST: holding = false; break;
    default: break;
    }
}
void make_car(lv_obj_t *parent, lv_obj_t **lines, bool dashboard) {
    for (unsigned i = 0; i < 12; ++i) {
        lines[i] = lv_line_create(parent);
        lv_obj_set_pos(lines[i], 0, 0);
        lv_obj_set_style_line_color(lines[i], lv_color_hex(dashboard ? accent : 0xc1d7e9), 0);
        lv_obj_set_style_line_width(lines[i], 2, 0);
    }
}
void draw_car(lv_obj_t **lines, lv_point_precise_t points[][2], float angle, bool dashboard) {
    // Procedural geometry is a replaceable asset placeholder, not the final car.
    static constexpr float vertices[8][3] = {
        {-70,-25,-35},{70,-25,-35},{70,-25,35},{-70,-25,35},
        {-40,20,-28},{35,20,-28},{35,20,28},{-40,20,28}
    };
    static constexpr unsigned edges[12][2] = {
        {0,1},{1,2},{2,3},{3,0},{4,5},{5,6},{6,7},{7,4},{0,4},{1,5},{2,6},{3,7}
    };
    const float c = std::cos(angle), s = std::sin(angle), scale = dashboard ? .85f : 1.7f;
    for (unsigned i = 0; i < 12; ++i) {
        for (unsigned j = 0; j < 2; ++j) {
            const auto &v = vertices[edges[i][j]];
            const float x = v[0] * c - v[2] * s, z = v[0] * s + v[2] * c;
            points[i][j] = {
                static_cast<lv_value_precise_t>(233 + scale * x),
                static_cast<lv_value_precise_t>((dashboard ? 239.0f : 224.0f) - scale * (v[1] + z * .35f))
            };
        }
        lv_line_set_points(lines[i], points[i], 2);
    }
}
void update(lv_timer_t *) {
    const auto time = now();
    if (!read_view(view)) return;
    if (view.editing && page != Page::Editor) show(Page::Editor);
    else if (!view.editing && page == Page::Editor) show(Page::Dashboard);
    if (holding && !moved && !consumed && time - pressed_at >= 2000 &&
        (page == Page::Dashboard || page == Page::Editor)) {
        consumed = true;
        send(page == Page::Dashboard ? Action::BeginEdit : Action::SaveTarget);
    }
    if (page == Page::Model) {
        if (automatic && model_at) model_angle += (time - model_at) * (6.2831853f / 13500);
        if (model_image) {
            float turn = std::fmod(model_angle, 6.2831853f);
            if (turn < 0) turn += 6.2831853f;
            const unsigned index = unsigned(turn / 6.2831853f * car_frame_count()) % car_frame_count();
            present_material(model_image, false, index);
        } else draw_car(model_lines, model_points, model_angle, false);
    }
    model_at = time;
    if (page == Page::Network) lv_label_set_text(network_address, view.address);
    if (page == Page::Editor) {
        lv_label_set_text_fmt(editor_current, "Saved: %04u RPM", view.dashboard.target);
        unsigned value = view.candidate;
        const unsigned weight[4] = {1000,100,10,1};
        for (unsigned i = 0; i < 4; ++i) {
            lv_label_set_text_fmt(digit_values[i], "%u", value / weight[i] % 10);
            lv_obj_set_style_bg_color(digits[i], lv_color_hex(i == view.selected ? 0x32614f : 0x202b36), 0);
        }
        const char *hint = "Swipe up/down. Hold 2s to save.";
        if (!view.candidate || view.save == View::Save::Invalid) hint = "Valid range: 0001 - 9999";
        if (view.save == View::Save::Failed) hint = "Save failed. Hold 2s to retry.";
        lv_label_set_text(editor_hint, hint);
    }
    if (page != Page::Dashboard) return;
    const auto &s = view.dashboard;
    if (s.data.rpm.valid) lv_label_set_text_fmt(rpm_label, "%d", s.data.rpm.value);
    else lv_label_set_text(rpm_label, "--");
    if (s.data.speed.valid) lv_label_set_text_fmt(speed_label, "%d km/h", s.data.speed.value);
    else lv_label_set_text(speed_label, "-- km/h");
    if (s.data.coolant.valid) lv_label_set_text_fmt(temperature, "%d °C", s.data.coolant.value);
    else lv_label_set_text(temperature, "-- °C");
    lv_label_set_text(status, !s.connected ? "OBD disconnected" :
                      (!s.data.rpm.valid ? "Waiting for data" : ""));
    lv_label_set_text_fmt(target_label, "PERFECT %04u", s.target);
    for (unsigned i = 0; i < obd::kGaugeCells; ++i)
        lv_obj_set_style_bg_color(cells[i], lv_color_hex(s.data.rpm.valid && i <= s.gauge_position ? accent : 0x28323d), 0);
    if (s.animation_period_ms && time - frame_at >= s.animation_period_ms) {
        frame = (frame + 1) % 8; frame_at = time;
    }
    if (!s.animation_period_ms) frame_at = time;
    if (dashboard_image) present_material(dashboard_image, true, frame);
    else draw_car(dash_lines, dash_points, frame * (6.2831853f / 8), true);
    if (s.effect == obd::EffectPhase::Playing) {
        lv_obj_remove_flag(effect, LV_OBJ_FLAG_HIDDEN);
        lv_obj_set_style_bg_opa(effect, time / 180 % 2 ? LV_OPA_90 : LV_OPA_50, 0);
    } else lv_obj_add_flag(effect, LV_OBJ_FLAG_HIDDEN);
}
}
void create_ui() {
    auto *screen = lv_screen_active();
    lv_obj_set_style_bg_color(screen, lv_color_hex(background), 0);
    lv_obj_set_style_bg_opa(screen, LV_OPA_COVER, 0);
    lv_obj_set_style_text_font(screen, &lv_font_montserrat_16, 0);
    for (auto &container : pages) {
        container = lv_obj_create(screen);
        lv_obj_remove_style_all(container);
        lv_obj_set_size(container, 466, 466);
        lv_obj_remove_flag(container, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_add_event_cb(container, touch, LV_EVENT_ALL, nullptr);
    }
    auto *model = pages[0], *menu = pages[1], *dashboard = pages[2], *editor = pages[3], *network = pages[4];
    label(model, "Car Display", 0, 55, &lv_font_montserrat_20);
    if (car_frame_count()) {
        model_image = lv_image_create(model);
        lv_obj_set_size(model_image, 360, 250);
        lv_obj_add_flag(model_image, LV_OBJ_FLAG_HIDDEN);
        lv_obj_align(model_image, LV_ALIGN_TOP_MID, 0, 96);
        lv_obj_remove_flag(model_image, LV_OBJ_FLAG_CLICKABLE);
    } else make_car(model, model_lines, false);
    mode_button = button(model, "Auto", -63, 352, 110, Page::Model);
    lv_obj_remove_event_cb(mode_button, navigate);
    lv_obj_add_event_cb(mode_button, [](lv_event_t *) {
        automatic = !automatic;
        lv_label_set_text(lv_obj_get_child(mode_button, 0), automatic ? "Auto" : "Touch");
    }, LV_EVENT_CLICKED, nullptr);
    button(model, LV_SYMBOL_LIST, 63, 352, 110, Page::Menu);
    label(menu, "Functions", 0, 68, &lv_font_montserrat_28);
    button(menu, "Car Display", 0, 144, 240, Page::Model);
    button(menu, "RPM", 0, 212, 240, Page::Dashboard);
    button(menu, "Wi-Fi", 0, 280, 240, Page::Network);
    label(dashboard, "RPM", 0, 71, &lv_font_montserrat_16, muted);
    rpm_label = label(dashboard, "--", 0, 92, &lv_font_montserrat_48);
    if (dashboard_frame_count()) {
        dashboard_image = lv_image_create(dashboard);
        lv_obj_set_size(dashboard_image, 248, 112);
        lv_obj_add_flag(dashboard_image, LV_OBJ_FLAG_HIDDEN);
        lv_obj_align(dashboard_image, LV_ALIGN_TOP_MID, 0, 180);
        lv_obj_remove_flag(dashboard_image, LV_OBJ_FLAG_CLICKABLE);
    } else make_car(dashboard, dash_lines, true);
    speed_label = label(dashboard, "-- km/h", -70, 294, &lv_font_montserrat_20);
    temperature = label(dashboard, "-- °C", 80, 294, &lv_font_montserrat_20);
    target_label = label(dashboard, "PERFECT 4000", 0, 330, &lv_font_montserrat_16, accent);
    status = label(dashboard, "OBD disconnected", 0, 354, &lv_font_montserrat_16, muted);
    button(dashboard, LV_SYMBOL_HOME, 0, 387, 80, Page::Menu);
    for (unsigned i = 0; i < obd::kGaugeCells; ++i) {
        const float angle = (150.0f + i * 4.8f) * .017453293f;
        auto *cell = cells[i] = lv_obj_create(dashboard);
        lv_obj_remove_style_all(cell);
        lv_obj_set_size(cell, 6, i % 5 == 0 ? 17 : 9);
        lv_obj_set_pos(cell, 230 + 207 * std::cos(angle), 225 + 207 * std::sin(angle));
        lv_obj_set_style_bg_opa(cell, LV_OPA_COVER, 0);
        lv_obj_remove_flag(cell, LV_OBJ_FLAG_CLICKABLE);
        if (i % 5 == 0) lv_obj_set_style_border_color(cell, lv_color_hex(0xffffff), 0);
        if (i % 5 == 0) lv_obj_set_style_border_width(cell, 1, 0);
    }
    label(editor, "Perfect target", 0, 78, &lv_font_montserrat_28);
    editor_current = label(editor, "Saved: 4000 RPM", 0, 134, &lv_font_montserrat_20, muted);
    for (unsigned i = 0; i < 4; ++i) {
        digits[i] = lv_obj_create(editor);
        lv_obj_remove_style_all(digits[i]);
        lv_obj_set_pos(digits[i], 73 + 80 * i, 192); lv_obj_set_size(digits[i], 76, 88);
        lv_obj_set_style_bg_opa(digits[i], LV_OPA_COVER, 0);
        lv_obj_set_style_radius(digits[i], 12, 0);
        lv_obj_add_flag(digits[i], LV_OBJ_FLAG_EVENT_BUBBLE);
        lv_obj_remove_flag(digits[i], LV_OBJ_FLAG_SCROLLABLE);
        digit_values[i] = lv_label_create(digits[i]);
        lv_obj_set_style_text_font(digit_values[i], &lv_font_montserrat_48, 0);
        lv_obj_set_style_text_color(digit_values[i], lv_color_hex(0xffffff), 0);
        lv_label_set_text(digit_values[i], "0"); lv_obj_center(digit_values[i]);
    }
    editor_hint = label(editor, "Swipe up/down. Hold 2s to save.", 0, 319);
    label(editor, "Each digit wraps independently", 0, 350, &lv_font_montserrat_16, muted);
    label(network, "Wi-Fi controller", 0, 100, &lv_font_montserrat_28);
    network_address = label(network, view.address, 0, 190, &lv_font_montserrat_20, accent);
    label(network, "Open on a phone on the same Wi-Fi", 0, 245);
    button(network, LV_SYMBOL_HOME, 0, 340, 90, Page::Menu);
    effect = lv_obj_create(dashboard);
    lv_obj_remove_style_all(effect); lv_obj_set_size(effect, 466, 466);
    lv_obj_set_style_bg_color(effect, lv_color_hex(0x317857), 0);
    lv_obj_remove_flag(effect, LV_OBJ_FLAG_CLICKABLE);
    auto *perfect = label(effect, "PERFECT", 0, 205, &lv_font_montserrat_48);
    lv_obj_remove_flag(perfect, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(effect, LV_OBJ_FLAG_HIDDEN);
    show(Page::Model);
    lv_obj_invalidate(screen);
    lv_timer_create(update, 33, nullptr);
}
} // namespace app
