#include "display_port.hpp"
#include "esp_lv_adapter.h"
#include "esp_lcd_panel_ops.h"
#include "esp_check.h"

namespace {
esp_err_t draw(lv_display_t *, esp_lcd_panel_handle_t panel, int x1, int y1,
               int x2, int y2, const void *pixels, void *) {
    // The board's native 6-column offset becomes a 6-row offset after MV.
    // Keeping (6,0) leaves old GRAM strips outside the refreshed viewport.
    const auto err = esp_lcd_panel_set_gap(panel, 0, 6);
    if (err != ESP_OK) return err;
    return esp_lcd_panel_draw_bitmap(panel, x1, y1, x2, y2, pixels);
}
}
void obd_configure_rotated_flush(lv_display_t *display) {
    esp_lv_adapter_draw_bitmap_callbacks_t callbacks = {};
    callbacks.custom_draw_bitmap = draw;
    ESP_ERROR_CHECK(esp_lv_adapter_set_draw_bitmap_callbacks(display, &callbacks, nullptr));
}
