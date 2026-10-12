"""Keep BSP 2.0.3's panel scan and use LVGL strip rotation for landscape."""
from pathlib import Path
import yaml

root = Path(__file__).resolve().parents[1]
project = root / "firmware/s3-car-app"
lock = yaml.safe_load((project / "dependencies.lock").read_text())
if lock["dependencies"]["waveshare/esp32_s3_touch_amoled_1_8"]["version"] != "2.0.3":
    raise SystemExit("Strip rotation patch requires the reviewed BSP 2.0.3")
source = project / "managed_components/waveshare__esp32_s3_touch_amoled_1_8/esp32_s3_touch_amoled_1_8.c"
text = source.read_text(encoding="utf-8")
original = text
old = "            .sw_rotate = false, // Car app: CO5300 supports native axis swap."
new = "            .sw_rotate = true,"
if old in text:
    if text.count(old) != 1:
        raise SystemExit("Unexpected BSP rotation configuration")
    text = text.replace(old, new)
elif new not in text:
    raise SystemExit("BSP has changed; review the strip rotation patch")
anchor = "static uint16_t panel_x_gap = 0;"
previous_helper = '''

// The CST820 panel has a portrait column offset. Native landscape moves that
// offset to rows; keep the manufacturer's portrait gap for the launcher.
esp_err_t bsp_car_set_landscape_gap(bool landscape)
{
    if (!panel_handle) return ESP_ERR_INVALID_STATE;
    return esp_lcd_panel_set_gap(panel_handle, landscape ? 0 : panel_x_gap,
                                landscape ? panel_x_gap : 0);
}
'''
helper = '''

// Software rotation keeps the panel in the manufacturer's portrait scan.
// Its physical column offset must stay on columns in both UI orientations.
esp_err_t bsp_car_set_landscape_gap(bool landscape)
{
    (void)landscape;
    if (!panel_handle) return ESP_ERR_INVALID_STATE;
    return esp_lcd_panel_set_gap(panel_handle, panel_x_gap, 0);
}
'''
if previous_helper in text:
    text = text.replace(previous_helper, helper)
elif "esp_err_t bsp_car_set_landscape_gap(bool landscape)" in text and helper not in text:
    raise SystemExit("Unexpected BSP car gap helper; review before patching")
if "esp_err_t bsp_car_set_landscape_gap(bool landscape)" not in text:
    if text.count(anchor) != 1:
        raise SystemExit("Unexpected BSP panel gap implementation")
    text = text.replace(anchor, anchor + helper)
rgb_start = "    const lvgl_port_display_rgb_cfg_t rgb_cfg = {"
rgb_end = "    lv_display_t *disp = lvgl_port_add_disp_rgb(&disp_cfg, &rgb_cfg);"
spi_registration = '''    // CO5300 is QSPI: release the flush buffer only after color transfer ends.
    lv_display_t *disp = lvgl_port_add_disp(&disp_cfg);'''
if rgb_start in text and rgb_end in text:
    begin = text.index(rgb_start)
    end = text.index(rgb_end, begin) + len(rgb_end)
    text = text[:begin] + spi_registration + text[end:]
elif spi_registration not in text:
    raise SystemExit("Unexpected BSP display registration; review before patching")
brightness_state = "static int car_awake_brightness = 70;"
if brightness_state not in text:
    text = text.replace(anchor, anchor + "\n" + brightness_state)
brightness_old = "    esp_lcd_panel_io_tx_param(io_handle, lcd_cmd, &param, 1);\n\n    return ESP_OK;"
brightness_new = '''    esp_err_t result = esp_lcd_panel_io_tx_param(io_handle, lcd_cmd, &param, 1);
    if (result == ESP_OK && brightness_percent > 0) car_awake_brightness = brightness_percent;
    return result;'''
if brightness_old in text:
    text = text.replace(brightness_old, brightness_new)
elif brightness_new not in text:
    raise SystemExit("Unexpected BSP brightness function; review before patching")
screen_helper = '''

esp_err_t bsp_car_screen_set_enabled(bool enabled)
{
    if (!panel_handle) return ESP_ERR_INVALID_STATE;
    esp_err_t result;
    if (enabled) {
        result = esp_lcd_panel_disp_on_off(panel_handle, true);
        if (result == ESP_OK) result = bsp_display_brightness_set(car_awake_brightness);
    } else {
        result = bsp_display_brightness_set(0);
        if (result == ESP_OK) result = esp_lcd_panel_disp_on_off(panel_handle, false);
    }
    return result;
}
'''
if "esp_err_t bsp_car_screen_set_enabled(bool enabled)" not in text:
    text = text.replace(helper, helper + screen_helper)
elif screen_helper not in text:
    raise SystemExit("Unexpected BSP screen helper; review before patching")
brightness_getter = '''

int bsp_car_get_awake_brightness(void)
{
    return car_awake_brightness;
}
'''
if "int bsp_car_get_awake_brightness(void)" not in text:
    text = text.replace(screen_helper, screen_helper + brightness_getter)
elif brightness_getter not in text:
    raise SystemExit("Unexpected BSP brightness getter; review before patching")
panel_reset_helper = '''

// V2's display/touch control lines are on TCA9554, not ESP32 GPIOs.
// Pulse only the three board display lines before any QSPI traffic. Preserve
// the other output latches/directions (including SD and audio controls).
static esp_err_t bsp_car_boot_panel_reset(void)
{
    ESP_RETURN_ON_ERROR(bsp_i2c_init(), TAG, "Initialize panel reset bus");
    i2c_master_dev_handle_t reset_device = NULL;
    const i2c_device_config_t reset_cfg = {
        .device_address = BSP_IO_EXPANDER_I2C_ADDRESS,
        .scl_speed_hz = CONFIG_BSP_I2C_CLK_SPEED_HZ,
    };
    ESP_RETURN_ON_ERROR(i2c_master_bus_add_device(i2c_handle, &reset_cfg, &reset_device),
                        TAG, "Create panel reset device");
    const uint8_t mask = 0x07; // V2 example: EXIO0 / EXIO1 / EXIO2
    uint8_t output = 0, direction = 0, readback[2] = {0};
    uint8_t reg = 0x01;
    esp_err_t result = i2c_master_transmit_receive(reset_device, &reg, 1, &output, 1, 100);
    reg = 0x03;
    if (result == ESP_OK) result = i2c_master_transmit_receive(reset_device, &reg, 1, &direction, 1, 100);
    if (result == ESP_OK) {
        ESP_LOGI(TAG, "TCA9554 before panel reset: output=%02x direction=%02x", output, direction);
        uint8_t write[2] = {0x01, output | mask};
        result = i2c_master_transmit(reset_device, write, 2, 100);
        write[0] = 0x03;
        write[1] = direction & ~mask;
        if (result == ESP_OK) result = i2c_master_transmit(reset_device, write, 2, 100);
        if (result == ESP_OK) {
            write[0] = 0x01;
            write[1] = output & ~mask;
            result = i2c_master_transmit(reset_device, write, 2, 100);
            if (result == ESP_OK) vTaskDelay(pdMS_TO_TICKS(300));
            // Always attempt to release reset, including a failed low pulse.
            write[1] = output | mask;
            const esp_err_t release_result = i2c_master_transmit(reset_device, write, 2, 100);
            if (result == ESP_OK) result = release_result;
            if (result == ESP_OK) vTaskDelay(pdMS_TO_TICKS(100));
        }
        reg = 0x01;
        if (result == ESP_OK) result = i2c_master_transmit_receive(reset_device, &reg, 1, &readback[0], 1, 100);
        reg = 0x03;
        if (result == ESP_OK) result = i2c_master_transmit_receive(reset_device, &reg, 1, &readback[1], 1, 100);
        if (result == ESP_OK && (readback[0] != (uint8_t)(output | mask) ||
                                readback[1] != (uint8_t)(direction & ~mask))) result = ESP_ERR_INVALID_RESPONSE;
        if (result == ESP_OK) ESP_LOGI(TAG, "V2 panel reset released: output=%02x direction=%02x; unrelated pins preserved",
                                      readback[0], readback[1]);
    }
    const esp_err_t remove_result = i2c_master_bus_rm_device(reset_device);
    if (result == ESP_OK) result = remove_result;
    ESP_RETURN_ON_ERROR(result, TAG, "V2 panel hardware reset failed");
    return ESP_OK;
}
'''
if "static esp_err_t bsp_car_boot_panel_reset(void)" not in text:
    if text.count(brightness_getter) != 1:
        raise SystemExit("Unexpected BSP insertion point for panel reset")
    text = text.replace(brightness_getter, brightness_getter + panel_reset_helper)
elif panel_reset_helper not in text:
    raise SystemExit("Unexpected BSP panel reset helper; review before patching")
reset_call = '    ESP_RETURN_ON_ERROR(bsp_car_boot_panel_reset(), TAG, "Prepare V2 display reset");\n\n'
spi_anchor = '    ESP_LOGI(TAG, "Initialize SPI bus");'
if reset_call not in text:
    if text.count(spi_anchor) != 1:
        raise SystemExit("Unexpected BSP SPI initialization")
    text = text.replace(spi_anchor, reset_call + spi_anchor)
for panel_op in ["esp_lcd_panel_reset(panel_handle)", "esp_lcd_panel_init(panel_handle)",
                 "esp_lcd_panel_disp_on_off(panel_handle, true)"]:
    text = text.replace(f"    {panel_op};", f"    ESP_ERROR_CHECK({panel_op});")
if text != original:
    source.write_text(text, encoding="utf-8")
print("BSP manufacturer scan, LVGL strip rotation, QSPI flush completion and V2 hardware reset ready")
