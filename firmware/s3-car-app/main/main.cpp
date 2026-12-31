/*
 * SPDX-FileCopyrightText: 2023-2026 Espressif Systems (Shanghai) CO LTD
 * SPDX-FileCopyrightText: 2026 Waveshare
 *
 * SPDX-License-Identifier: CC0-1.0
 */

#include <algorithm>
#include <atomic>
#include <limits>
#include <new>

#include "bsp/esp-bsp.h"
#include "driver/gpio.h"
#include "esp_brookesia.hpp"
#include "systems/phone/stylesheets/default/dark/stylesheet.hpp"
#include "esp_err.h"
#include "esp_log.h"
#include "freertos/task.h"
#include "nvs.h"
#include "nvs_flash.h"

#include "CarDisplay.hpp"
#include "CarPack.hpp"
#include "ScreenPower.hpp"
#include "car_sd_install.hpp"
#include "storage_service.h"

#ifdef ESP_UTILS_LOG_TAG
#undef ESP_UTILS_LOG_TAG
#endif
#define ESP_UTILS_LOG_TAG "BrookesiaFirmware"
#include "esp_lib_utils.h"

using namespace esp_brookesia;
using namespace esp_brookesia::gui;
using namespace esp_brookesia::systems::phone;

// Reviewed SPI port extension; allocates only after all startup services.
extern "C" bool car_spi_pipeline_enable(lv_display_t *display);

namespace {

constexpr gpio_num_t BOOT_GPIO = GPIO_NUM_0;
constexpr char SELECTION_NAMESPACE[] = "car_display";
constexpr char SELECTION_KEY[] = "last_slot_v2";
constexpr char LEGACY_SELECTION_KEY[] = "last_slot";
std::atomic<uint32_t> last_car_slot{0};

// esp_lvgl_port's own ESP_LVGL_PORT_INIT_CONFIG() default of 7168 bytes is sized
// for the plain LVGL peripheral demos.  The Brookesia phone launcher resolves a
// much deeper style/event chain while it builds and redraws the app grid, so the
// LVGL worker task overruns that default and takes the system down with a
// "***ERROR*** A stack overflow in task taskLVGL" panic.  Give it the same
// headroom the other Waveshare Brookesia firmwares use, and keep the stack in
// internal RAM as esp_lvgl_port does by default.
#define LVGL_PORT_INIT_CONFIG()                                         \
    {                                                                   \
        .task_priority = 4,                                             \
        .task_stack = 20 * 1024,                                        \
        .task_affinity = 0,                                             \
        .task_max_sleep_ms = 500,                                       \
        .task_stack_caps = MALLOC_CAP_INTERNAL | MALLOC_CAP_DEFAULT,    \
        .timer_period_ms = 5,                                           \
    }

esp_err_t init_nvs()
{
    esp_err_t result = nvs_flash_init();
    if (result == ESP_ERR_NVS_NO_FREE_PAGES || result == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        result = nvs_flash_erase();
        if (result == ESP_OK) {
            result = nvs_flash_init();
        }
    }
    return result;
}

bool install_app(Phone *phone, systems::base::App *app, const char *name)
{
    if (phone == nullptr || app == nullptr) {
        ESP_UTILS_LOGE("Create %s failed", name);
        return false;
    }
    const int app_id = phone->getManager().installApp(app);
    if (app_id < systems::base::App::APP_ID_MIN) {
        ESP_UTILS_LOGE("Install %s failed", name);
        return false;
    }
    ESP_UTILS_LOGI("Installed %s (id: %d)", name, app_id);
    return true;
}

bool open_car(Phone *phone, size_t slot)
{
    auto *app = apps::CarDisplay::requestInstance(slot);
    const systems::base::Context::AppEventData event = {
        .id = app->getId(),
        .type = systems::base::Context::AppEventType::START,
        .data = nullptr,
    };
    return phone->sendAppEvent(&event) && phone->getManager().getActiveApp() == app;
}

void remember_car_start(lv_event_t *event)
{
    using Context = systems::base::Context;
    const auto *app_event = static_cast<const Context::AppEventData *>(lv_event_get_param(event));
    if (app_event == nullptr || app_event->type != Context::AppEventType::START) return;

    auto *phone = static_cast<Phone *>(lv_event_get_user_data(event));
    const auto *active = phone->getManager().getActiveApp();
    if (active == nullptr || active->getId() != app_event->id) return;
    for (uint32_t slot = 0; slot < car_apps::COUNT; ++slot) {
        if (active == apps::CarDisplay::requestInstance(slot)) {
            last_car_slot.store(slot);
            return;
        }
    }
}

void service_car_selection(Phone *phone, bool nvs_ready, nvs_handle_t nvs, uint32_t saved_slot)
{
    const gpio_config_t config = {
        .pin_bit_mask = 1ULL << BOOT_GPIO,
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    const esp_err_t gpio_result = gpio_config(&config);
    if (gpio_result != ESP_OK) {
        ESP_UTILS_LOGW("BOOT button unavailable: %s", esp_err_to_name(gpio_result));
        if (!nvs_ready) return;
    }

    // Require a stable release first if BOOT is held as the firmware starts.
    bool stable_pressed = true;
    bool last_sample_pressed = true;
    TickType_t sample_changed = xTaskGetTickCount();
    TickType_t save_retry_started = sample_changed;
    bool retry_save = false;
    for (;;) {
        const TickType_t now = xTaskGetTickCount();
        if (gpio_result == ESP_OK) {
            const bool pressed = gpio_get_level(BOOT_GPIO) == 0;
            if (pressed != last_sample_pressed) {
                last_sample_pressed = pressed;
                sample_changed = now;
            }
            if (pressed != stable_pressed && now - sample_changed >= pdMS_TO_TICKS(30)) {
                stable_pressed = pressed;
                if (pressed && bsp_display_lock(1000)) {
                    if (!CarPack::installing.load() && !screen_power_is_off()) {
                        const size_t next_slot = (last_car_slot.load() + 1) % car_apps::COUNT;
                        if (!open_car(phone, next_slot)) {
                            ESP_UTILS_LOGW("BOOT switch to %s failed", car_apps::NAMES[next_slot]);
                        }
                    }
                    bsp_display_unlock();
                }
            }
        }

        // The launcher callback only records the selection in RAM. Commit on
        // this task outside the display lock, and only when the slot changes.
        const uint32_t selected = last_car_slot.load();
        if (nvs_ready && (selected != saved_slot || retry_save) &&
            (!retry_save || now - save_retry_started >= pdMS_TO_TICKS(1000))) {
            esp_err_t result = nvs_set_u32(nvs, SELECTION_KEY, selected);
            if (result == ESP_OK) result = nvs_commit(nvs);
            retry_save = result != ESP_OK;
            if (retry_save) {
                save_retry_started = xTaskGetTickCount();
                ESP_UTILS_LOGW("Save Car Display selection failed: %s", esp_err_to_name(result));
            } else {
                saved_slot = selected;
            }
        }
        vTaskDelay(pdMS_TO_TICKS(10));
    }
}

lv_obj_t *create_boot_splash(lv_display_t *display)
{
    if (display == nullptr) {
        return nullptr;
    }

    lv_obj_t *root = lv_obj_create(lv_display_get_layer_top(display));
    if (root == nullptr) {
        return nullptr;
    }

    const int width = lv_display_get_horizontal_resolution(display);
    const int height = lv_display_get_vertical_resolution(display);
    const int shortest_side = std::max(1, std::min(width, height));
    const int spinner_size = std::max(42, shortest_side / 6);
    const int title_offset = std::max(30, shortest_side / 10);

    lv_obj_remove_style_all(root);
    lv_obj_set_size(root, width, height);
    lv_obj_set_style_bg_color(root, lv_color_hex(0x101417), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(root, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_add_flag(root, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(root, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_GESTURE_BUBBLE);

    lv_obj_t *spinner = lv_spinner_create(root);
    lv_obj_t *title = lv_label_create(root);
    lv_obj_t *subtitle = lv_label_create(root);
    if (spinner == nullptr || title == nullptr || subtitle == nullptr) {
        lv_obj_delete(root);
        return nullptr;
    }

    lv_obj_set_size(spinner, spinner_size, spinner_size);
    lv_obj_set_style_arc_width(spinner, std::max(3, spinner_size / 14), LV_PART_MAIN);
    lv_obj_set_style_arc_width(spinner, std::max(3, spinner_size / 14), LV_PART_INDICATOR);
    lv_obj_set_style_arc_color(spinner, lv_color_hex(0x303C43), LV_PART_MAIN);
    lv_obj_set_style_arc_color(spinner, lv_color_hex(0x27C1A8), LV_PART_INDICATOR);
    lv_obj_align(spinner, LV_ALIGN_CENTER, 0, -title_offset * 2);

    lv_label_set_text(title, "ESP32-S3 Touch AMOLED 1.8");
    lv_obj_set_width(title, width - std::max(24, width / 12));
    lv_obj_set_style_text_align(title, LV_TEXT_ALIGN_CENTER, LV_PART_MAIN);
    lv_obj_set_style_text_font(title, &lv_font_montserrat_20, LV_PART_MAIN);
    lv_obj_set_style_text_color(title, lv_color_hex(0xF7F9FA), LV_PART_MAIN);
    lv_obj_align(title, LV_ALIGN_CENTER, 0, -title_offset / 3);

    lv_label_set_text(subtitle, "Starting Brookesia");
    lv_obj_set_width(subtitle, width - std::max(24, width / 12));
    lv_obj_set_style_text_align(subtitle, LV_TEXT_ALIGN_CENTER, LV_PART_MAIN);
    lv_obj_set_style_text_font(subtitle, &lv_font_montserrat_16, LV_PART_MAIN);
    lv_obj_set_style_text_color(subtitle, lv_color_hex(0xA8B1B8), LV_PART_MAIN);
    lv_obj_align(subtitle, LV_ALIGN_CENTER, 0, title_offset);
    return root;
}

} // namespace

extern "C" void app_main(void)
{
    ESP_UTILS_LOGI("Starting ESP32-S3-Touch-AMOLED-1.8 Brookesia firmware");

    // Start through the explicit configuration entry point so the LVGL worker
    // task is created with the enlarged stack above.
    //
    // This BSP honors only lvgl_port_cfg here: bsp_display_lcd_init() builds its
    // own lvgl_port_display_cfg_t from the BSP Kconfig, so buffer_size,
    // double_buffer and flags are deliberately left out instead of pretending to
    // configure them.  The draw buffer geometry therefore comes from
    // CONFIG_BSP_DISPLAY_LVGL_BUF_HEIGHT (see sdkconfig.defaults), which must
    // stay small enough that the internal DMA bounce buffer esp_lcd needs for a
    // PSRAM draw buffer always fits (see the note in sdkconfig.defaults).
    bsp_display_cfg_t display_config = {
        .lvgl_port_cfg = LVGL_PORT_INIT_CONFIG(),
    };
    lv_display_t *display = bsp_display_start_with_config(&display_config);
    ESP_UTILS_CHECK_NULL_EXIT(display, "Start display failed");
    ESP_UTILS_CHECK_ERROR_EXIT(
        bsp_display_brightness_set(70), "Set initial display brightness failed"
    );

    LvLock::registerCallbacks([](int timeout_ms) {
        // The BSP uses zero as an indefinite wait. Brookesia's negative
        // default therefore maps directly to that board-level contract.
        return bsp_display_lock(timeout_ms < 0 ? 0U : static_cast<uint32_t>(timeout_ms));
    }, []() {
        bsp_display_unlock();
        return true;
    });

    if (!bsp_display_lock(1000)) {
        ESP_UTILS_LOGE("Lock display for boot splash failed");
        return;
    }
    lv_obj_t *boot_splash = create_boot_splash(display);
    if (boot_splash != nullptr) {
        lv_refr_now(display);
    }
    bsp_display_unlock();

    ESP_UTILS_CHECK_ERROR_EXIT(init_nvs(), "Initialize NVS failed");
    nvs_handle_t selection_nvs = 0;
    const esp_err_t nvs_result = nvs_open(SELECTION_NAMESPACE, NVS_READWRITE, &selection_nvs);
    uint32_t boot_slot = 0;
    if (nvs_result == ESP_OK) {
        uint32_t stored_slot = 0;
        esp_err_t result = nvs_get_u32(selection_nvs, SELECTION_KEY, &stored_slot);
        if (result == ESP_ERR_NVS_NOT_FOUND) {
            uint8_t legacy_slot = 0;
            result = nvs_get_u8(selection_nvs, LEGACY_SELECTION_KEY, &legacy_slot);
            stored_slot = legacy_slot;
        }
        if (result == ESP_OK && stored_slot < car_apps::COUNT) {
            boot_slot = stored_slot;
        }
    } else {
        ESP_UTILS_LOGW("Car Display selection storage unavailable: %s", esp_err_to_name(nvs_result));
    }
    last_car_slot.store(boot_slot);

    ESP_UTILS_CHECK_ERROR_EXIT(storage_service_init(), "Initialize SD storage service failed");

    // No media/AI apps: do not allocate idle codec/I2S or chat-history tasks.
    Phone *phone = new (std::nothrow) Phone();
    ESP_UTILS_CHECK_NULL_EXIT(phone, "Create phone failed");

    {
        LvLockGuard gui_guard;
        // Keep status content clear of the AMOLED's rounded corners. Configure
        // the stylesheet before begin; reserve an independent gap above apps.
        auto desktop_style = systems::phone::STYLESHEET_DEFAULT_DARK;
        desktop_style.core.name = "S3 AMOLED safe status bar";
        auto &bar = desktop_style.display.status_bar.data;
        bar.main.size = gui::StyleSize::RECT_W_PERCENT(100, 44);
        bar.main.size_min = bar.main.size;
        bar.main.size_max = bar.main.size;
        bar.main.text_font = gui::StyleFont::HEIGHT(26);
        bar.icon_common_size = gui::StyleSize::SQUARE(26);
        for (int area = 0; area < bar.area.num; ++area) {
            bar.area.data[area].layout_column_start_offset = 32;
        }
        // A new car closes the previous one before changing rotation or taking the SD lease.
        desktop_style.core.manager.app.max_running_num = 1;
        desktop_style.display.flags.enable_app_launcher_flex_size = 0;
        constexpr int launcher_top = 76;
        constexpr int launcher_bottom = 28;
        constexpr int icon_size = 150;
        const int table_width = lv_display_get_horizontal_resolution(display);
        const int table_height = lv_display_get_vertical_resolution(display) - launcher_top - launcher_bottom;
        const int columns = table_width / icon_size;
        const int rows = table_height / icon_size;
        ESP_UTILS_CHECK_FALSE_EXIT(columns > 0 && rows > 0, "No room for a launcher icon");
        const size_t icons_per_page = columns * rows;
        const size_t page_count = 1 + (car_apps::COUNT - 1) / icons_per_page;

        auto &launcher_style = desktop_style.display.app_launcher.data;
        using LauncherPageCount = decltype(launcher_style.table.default_num);
        ESP_UTILS_CHECK_FALSE_EXIT(page_count <= std::numeric_limits<LauncherPageCount>::max(),
                                   "Vehicle list exceeds launcher page capacity");
        launcher_style.main.y_start = launcher_top;
        launcher_style.main.size = gui::StyleSize::RECT_W_PERCENT(100, table_height + launcher_bottom);
        launcher_style.table.default_num = static_cast<LauncherPageCount>(page_count);
        launcher_style.table.size = gui::StyleSize::RECT_W_PERCENT(100, table_height);
        auto &desktop_icon = launcher_style.icon;
        desktop_icon.main.size = gui::StyleSize::SQUARE(icon_size);
        desktop_icon.main.layout_row_pad = 10;
        desktop_icon.image.default_size = gui::StyleSize::SQUARE(110);
        desktop_icon.image.press_size = gui::StyleSize::SQUARE(99);
        desktop_icon.label.text_font = gui::StyleFont::SIZE(18);
        ESP_UTILS_CHECK_FALSE_EXIT(phone->addStylesheet(desktop_style), "Add desktop stylesheet failed");
        ESP_UTILS_CHECK_FALSE_EXIT(phone->begin(), "Begin phone failed");
        ESP_UTILS_LOGI("Desktop status bar: height=44, side inset=32, icon size=26");
        ESP_UTILS_LOGI("Desktop: %u car apps, %u pages, image=110 text=18, bottom inset=28",
                       static_cast<unsigned>(car_apps::COUNT),
                       static_cast<unsigned>(page_count));
        const auto &launcher = phone->getStylesheet()->display.app_launcher.data;
        ESP_UTILS_LOGI("Desktop grid: y=%d height=%d, table=%dx%d, icon=%dx%d, columns=%d rows=%d",
                       launcher.main.y_start, launcher.main.size.height,
                       launcher.table.size.width, launcher.table.size.height,
                       launcher.icon.main.size.width, launcher.icon.main.size.height,
                       launcher.table.size.width / launcher.icon.main.size.width,
                       launcher.table.size.height / launcher.icon.main.size.height);

        for (size_t i = 0; i < car_apps::COUNT; ++i) {
            ESP_UTILS_CHECK_FALSE_EXIT(
                install_app(phone, apps::CarDisplay::requestInstance(i), car_apps::NAMES[i]),
                "Install Car Display failed"
            );
        }
        // Register after begin so the manager processes START first.
        ESP_UTILS_CHECK_FALSE_EXIT(phone->registerAppEventCallback(remember_car_start, phone),
                                   "Observe Car Display selection failed");

    }

    const esp_err_t power_result = screen_power_start();
    if (power_result != ESP_OK) ESP_UTILS_LOGW("PWR screen toggle unavailable: %s", esp_err_to_name(power_result));
    ESP_UTILS_LOGI("Brookesia firmware is ready");
    ESP_UTILS_CHECK_ERROR_EXIT(car_sd_install_start(), "Start local USB car installer failed");
    {
        LvLockGuard gui_guard;
        (void)car_spi_pipeline_enable(display);
        if (boot_splash != nullptr) {
            lv_obj_delete(boot_splash);
        }
        // Use the same START event as a launcher tap so Brookesia owns the
        // lifecycle, navigation and portrait restoration when Home is used.
        if (open_car(phone, boot_slot)) {
            ESP_UTILS_LOGI("Boot auto-open: Car Display started (%s)", car_apps::NAMES[boot_slot]);
        } else {
            ESP_UTILS_LOGW("Boot auto-open failed; Car Display remains available on desktop");
        }
    }
    service_car_selection(phone, nvs_result == ESP_OK, selection_nvs, boot_slot);
}
