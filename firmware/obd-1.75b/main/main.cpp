#include "runtime.hpp"
#include "material.hpp"
#include "display_port.hpp"
#include "bsp/esp-bsp.h"
#include "esp_check.h"
#include "nvs_flash.h"
#include "esp_log.h"

extern "C" void app_main() {
    // Do not erase NVS on initialization failure: preserve existing settings.
    ESP_ERROR_CHECK(nvs_flash_init());
    app::start_runtime();
    app::start_network();
    bsp_display_cfg_t display = {};
    display.lv_adapter_cfg = ESP_LV_ADAPTER_DEFAULT_CONFIG();
    // This QSPI/OTHER adapter does not rotate pixels. Rotate the CO5300 panel
    // itself below and keep the adapter at zero to avoid a second transform.
    display.rotation = ESP_LV_ADAPTER_ROTATE_0;
    display.tear_avoid_mode = ESP_LV_ADAPTER_TEAR_AVOID_MODE_NONE;
    // Original raw touch -> upright was (466-x,466-y). Inverse mapping for
    // clockwise panel rotation is now (466-y,x). The touch library mirrors
    // before swapping axes; CST9217 has no hardware mirror callbacks.
    display.touch_flags.swap_xy = 1;
    display.touch_flags.mirror_x = 0;
    display.touch_flags.mirror_y = 1;
    auto *screen = bsp_display_start_with_config(&display);
    ESP_ERROR_CHECK(screen ? ESP_OK : ESP_FAIL);
    app::init_material();
    // BSP 3.x returns esp_err_t (ESP_OK on success), not a boolean.
    ESP_ERROR_CHECK(bsp_display_lock(UINT32_MAX));
    ESP_ERROR_CHECK(bsp_display_rotation_set(BSP_DISPLAY_ROTATE_90));
    obd_configure_rotated_flush(screen);
    ESP_LOGI("obd_boot", "Rotated viewport: 466x466, flush gap=(0,6), full background repaint");
    ESP_LOGI("obd_boot", "Orientation: USB bottom, CO5300 MADCTL=0x60, touch swap=1 mirror_x=0 mirror_y=1");
    app::create_ui();
    bsp_display_unlock();
    ESP_LOGI("obd_boot", "UI ready: Car Display; Auto/Touch, RPM, Perfect settings, Wi-Fi address");
}
