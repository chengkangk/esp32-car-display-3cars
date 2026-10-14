"""Instrument reviewed esp_lvgl_port 2.9.0 and block instead of spinning on DMA."""
from pathlib import Path
import yaml
import json
import re
root = Path(__file__).resolve().parents[1]
lock = yaml.safe_load((root / 'firmware/s3-car-app/dependencies.lock').read_text())
if lock['dependencies']['espressif/esp_lvgl_port']['version'] != '2.9.0':
    raise SystemExit('Performance patch requires reviewed esp_lvgl_port 2.9.0')
source = root / "firmware/s3-car-app/managed_components/espressif__esp_lvgl_port/src/lvgl9/esp_lvgl_port_disp.c"
text = source.read_text(encoding="utf-8")
if "/* CAR_PERF_HOOKS:" not in text:
    block = '''/* CAR_PERF_HOOKS: implemented by CarDisplay; one outstanding LVGL flush. */
#include "esp_timer.h"
extern void car_perf_flush_begin(bool last, uint32_t pixels);
extern void car_perf_flush_submit(uint32_t rotate_us);
extern void car_perf_flush_done(void);
'''
    # Prototypes use bool/uint32_t, so place after standard header includes.
    anchor = 'static void lvgl_port_flush_callback(lv_display_t *drv, const lv_area_t *area, uint8_t *color_map);'
    assert text.count(anchor) == 1
    text = text.replace(anchor, block + '\n' + anchor)
    anchor = '    lv_disp_flush_ready(disp_drv);'
    pos = text.index(anchor, text.index('static bool lvgl_port_flush_io_ready_callback(', text.index('return disp;')))
    text = text[:pos] + '    car_perf_flush_done();\n' + text[pos:]
    anchor = '    int offsetx1 = area->x1;'
    assert text.count(anchor) == 1
    text = text.replace(anchor, '''    car_perf_flush_begin(lv_display_flush_is_last(drv), lv_area_get_size(area));
    const int64_t car_rotate_start = esp_timer_get_time();
''' + anchor)
    anchor = '    if ((disp_ctx->disp_type == LVGL_PORT_DISP_TYPE_RGB || disp_ctx->disp_type == LVGL_PORT_DISP_TYPE_DSI)'
    assert text.count(anchor) == 1
    text = text.replace(anchor, '    car_perf_flush_submit((uint32_t)(esp_timer_get_time() - car_rotate_start));\n' + anchor)
    source.write_text(text, encoding="utf-8")
print("QSPI completion performance hooks ready")

text = source.read_text(encoding="utf-8")
if '/* CAR_SPI_WAIT:' not in text:
    anchor = 'static void lvgl_port_flush_callback(lv_display_t *drv, const lv_area_t *area, uint8_t *color_map);'
    helper = '''/* CAR_SPI_WAIT: LVGL waits before reusing either draw or rotation buffers. */
static void car_spi_flush_wait(lv_display_t *disp)
{
    lvgl_port_display_ctx_t *ctx = lv_display_get_driver_data(disp);
    xSemaphoreTake(ctx->trans_sem, portMAX_DELAY);
}
'''
    assert text.count(anchor) == 1
    text = text.replace(anchor, helper + '\n' + anchor)
    anchor = '    lv_display_set_flush_cb(disp, lvgl_port_flush_callback);'
    text = text.replace(anchor, '''    if (disp_ctx->disp_type == LVGL_PORT_DISP_TYPE_OTHER) {
        trans_sem = xSemaphoreCreateBinary();
        ESP_GOTO_ON_FALSE(trans_sem, ESP_ERR_NO_MEM, err, TAG, "SPI completion semaphore");
        disp_ctx->trans_sem = trans_sem;
        lv_display_set_flush_wait_cb(disp, car_spi_flush_wait);
    }
''' + anchor)
    anchor = '    car_perf_flush_done();\n    lv_disp_flush_ready(disp_drv);\n    return false;'
    assert text.count(anchor) == 1
    text = text.replace(anchor, '''    car_perf_flush_done();
    BaseType_t wake = pdFALSE;
    lvgl_port_display_ctx_t *ctx = lv_display_get_driver_data(disp_drv);
    xSemaphoreGiveFromISR(ctx->trans_sem, &wake);
    lv_disp_flush_ready(disp_drv);
    return wake == pdTRUE;''')
    anchor = '    car_perf_flush_begin(lv_display_flush_is_last(drv), lv_area_get_size(area));'
    text = text.replace(anchor, '    xSemaphoreTake(disp_ctx->trans_sem, 0); // discard a completed previous transfer\n' + anchor)
    source.write_text(text, encoding='utf-8')

bsp = root / 'firmware/s3-car-app/managed_components/waveshare__esp32_s3_touch_amoled_1_8/esp32_s3_touch_amoled_1_8.c'
text = bsp.read_text(encoding='utf-8')
if '/* CAR_DMA_DOUBLE */' not in text:
    anchor = '        .buffer_size = buffer_size,\n'
    assert text.count(anchor) == 1
    text = text.replace(anchor, anchor + '        .double_buffer = true, /* CAR_DMA_DOUBLE */\n')
    anchor = '            .sw_rotate = true,\n            .buff_dma = false,'
    assert text.count(anchor) == 1
    text = text.replace(anchor, '            .sw_rotate = true,\n            .buff_dma = true,')
    anchor = '    const sdmmc_host_t host = SDMMC_HOST_DEFAULT();'
    assert text.count(anchor) == 1
    text = text.replace(anchor, '''    sdmmc_host_t host = SDMMC_HOST_DEFAULT();
    // 8 KiB DMA bounce chunks replace one command for each PSRAM sector.
    host.unaligned_multi_block_rw_max_chunk_size = 16;''')
    bsp.write_text(text, encoding='utf-8')
print('DMA double buffers, blocking completion and multi-sector SD reads ready')

# Keep rendering storage in PSRAM. Only the shared, completion-protected SPI
# staging/rotation buffer must consume scarce internal DMA RAM.
text = bsp.read_text(encoding='utf-8')
before = text
text = text.replace('            .sw_rotate = true,\n            .buff_dma = true,',
                    '            .sw_rotate = true,\n            .buff_dma = false,')
text = text.replace('#if CONFIG_BSP_DISPLAY_LVGL_PSRAM\n            .buff_spiram = false,\n#endif',
                    '            .buff_spiram = true, // Explicit PSRAM rendering storage')
if text != before:
    bsp.write_text(text, encoding='utf-8')
text = source.read_text(encoding='utf-8')
before = text
text = text.replace('disp_ctx->draw_buffs[2] = heap_caps_malloc(buffer_size * color_bytes, buff_caps);',
                    'disp_ctx->draw_buffs[2] = heap_caps_malloc(buffer_size * color_bytes, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);')
anchor = '    if (disp_ctx->flags.swap_bytes) {\n        size_t len = lv_area_get_size(area);'
portrait = '''    /* CAR_DMA_PORTRAIT: reuse the DMA scratch even when software rotation is zero. */
    if (disp_ctx->current_rotation == LV_DISPLAY_ROTATION_0 && disp_ctx->draw_buffs[2]) {
        memcpy(disp_ctx->draw_buffs[2], color_map, lv_area_get_size(area) * 2);
        color_map = (uint8_t *)disp_ctx->draw_buffs[2];
    }
'''
# Older marker check looked for a closing comment immediately after the name,
# so every build duplicated this block. Normalize it before adding it once.
text = text.replace(portrait, '')
if '/* CAR_ROW_ROTATE:' in text:
    anchor = '    if (disp_ctx->flags.swap_bytes && !car_bytes_swapped) {\n        size_t len = lv_area_get_size(area);'
assert text.count(anchor) == 1
text = text.replace(anchor, portrait + anchor)
if text != before:
    source.write_text(text, encoding='utf-8')
print('Two PSRAM rendering buffers plus one completion-protected internal DMA buffer ready')

# Keep the reviewed optimization source under components/, and copy it beside
# the patched port so component-manager regeneration remains reproducible.
header_source = root / 'components/CarDisplay/CarRotate565.h'
header_target = source.parent / 'CarRotate565.h'
if not header_target.exists() or header_target.read_bytes() != header_source.read_bytes():
    header_target.write_bytes(header_source.read_bytes())
text = source.read_text(encoding='utf-8')
if '/* CAR_ROW_ROTATE:' not in text:
    anchor = '#include "esp_timer.h"'
    assert text.count(anchor) == 1
    text = text.replace(anchor, anchor + '\n#include "CarRotate565.h"')
    anchor = '    const int64_t car_rotate_start = esp_timer_get_time();'
    assert text.count(anchor) == 1
    text = text.replace(anchor, anchor + '\n    bool car_bytes_swapped = false;')
    anchor = '            if (disp_ctx->current_rotation == LV_DISPLAY_ROTATION_180) {'
    assert text.count(anchor) == 1
    text = text.replace(anchor, '''            /* CAR_ROW_ROTATE: source-contiguous PSRAM access, fused byte swap. */
            if (cf == LV_COLOR_FORMAT_RGB565 &&
                (disp_ctx->current_rotation == LV_DISPLAY_ROTATION_90 ||
                 disp_ctx->current_rotation == LV_DISPLAY_ROTATION_270)) {
                car_rotate565_rows((const uint16_t *)color_map, (uint16_t *)disp_ctx->draw_buffs[2],
                    ww, hh, w_stride, h_stride,
                    disp_ctx->current_rotation == LV_DISPLAY_ROTATION_270, disp_ctx->flags.swap_bytes);
                car_bytes_swapped = disp_ctx->flags.swap_bytes;
            } else if (disp_ctx->current_rotation == LV_DISPLAY_ROTATION_180) {''')
    anchor = '    if (disp_ctx->flags.swap_bytes) {\n        size_t len = lv_area_get_size(area);'
    assert text.count(anchor) == 1
    text = text.replace(anchor, '    if (disp_ctx->flags.swap_bytes && !car_bytes_swapped) {\n        size_t len = lv_area_get_size(area);')
    source.write_text(text, encoding='utf-8')
print('RGB565 source-row rotation and fused byte swap ready; DMA completion ownership retained')

# This BSP ignores the buffer-size fields passed to start_with_config. Keep the
# reviewed 30/60-row experiment explicit without changing global sdkconfig and
# recompiling every unrelated component. Both PSRAM buffers and the one DMA
# scratch follow buffer_size; the QSPI bus already allows a full-frame transfer.
profile_path = root / 'tools/s3_performance_profile.json'
draw_rows = json.loads(profile_path.read_text())['draw_rows'] if profile_path.exists() else 30
if draw_rows not in (30, 40, 60):
    raise SystemExit('Only the 30/40/60 row sizes are supported')
text = bsp.read_text(encoding='utf-8')
before = text
pattern = r'    buffer_size = BSP_LCD_H_RES \* (?:LVGL_BUFFER_HEIGHT|(?:30|40|60));(?: /\* CAR_DRAW_ROWS \*/)?'
assert len(re.findall(pattern, text)) == 1
text = re.sub(pattern, f'    buffer_size = BSP_LCD_H_RES * {draw_rows}; /* CAR_DRAW_ROWS */', text)
if '/* CAR_BUFFER_REPORT */' not in text:
    anchor = '    lv_display_add_event_cb(disp, rounder_event_cb, LV_EVENT_INVALIDATE_AREA, NULL);'
    assert text.count(anchor) == 1
    text = text.replace(anchor, '''    /* CAR_BUFFER_REPORT */
    ESP_LOGI(TAG, "Car display: draw_rows=%d, two PSRAM draw buffers, DMA scratch=%d bytes, QSPI=40MHz",
             buffer_size / BSP_LCD_H_RES, buffer_size * 2);
''' + anchor)
if text != before: bsp.write_text(text, encoding='utf-8')
print(f'Display profile: {draw_rows} rows, QSPI 40 MHz unchanged')

# The board routes only SD D0. Change the clock independently of LCD QSPI;
# the protocol negotiates high-speed support with the card during mounting.
sd_clock = json.loads(profile_path.read_text()).get('sd_clock_mhz', 20)
if sd_clock not in (20, 40):
    raise SystemExit('Only SDMMC 20/40 MHz, 1-bit profiles are supported')
text = bsp.read_text(encoding='utf-8')
before = text
assert text.count('        .width = 1,') == 1
if '/* CAR_SD_CLOCK */' not in text:
    anchor = '    sdmmc_host_t host = SDMMC_HOST_DEFAULT();'
    assert text.count(anchor) == 1
    text = text.replace(anchor, anchor + '\n    host.max_freq_khz = SDMMC_FREQ_DEFAULT; /* CAR_SD_CLOCK */')
pattern = r'    host.max_freq_khz = SDMMC_FREQ_(?:DEFAULT|HIGHSPEED); /\* CAR_SD_CLOCK \*/'
assert len(re.findall(pattern, text)) == 1
text = re.sub(pattern, '    host.max_freq_khz = SDMMC_FREQ_' +
              ('HIGHSPEED' if sd_clock == 40 else 'DEFAULT') + '; /* CAR_SD_CLOCK */', text)
if '/* CAR_SD_REPORT:' not in text:
    anchor = '    return esp_vfs_fat_sdmmc_mount(BSP_SD_MOUNT_POINT, &host, &slot_config, &mount_config, &bsp_sdcard);'
    assert text.count(anchor) == 1
    text = text.replace(anchor, '''    /* CAR_SD_REPORT: requested clock is not proof of the negotiated clock. */
    esp_err_t result = esp_vfs_fat_sdmmc_mount(BSP_SD_MOUNT_POINT, &host, &slot_config, &mount_config, &bsp_sdcard);
    if (result == ESP_OK && bsp_sdcard) {
        ESP_LOGI(TAG, "Car SD: requested=%u kHz negotiated=%u kHz actual=%u kHz width=%u bit",
                 (unsigned)host.max_freq_khz, (unsigned)bsp_sdcard->max_freq_khz,
                 (unsigned)bsp_sdcard->real_freq_khz, (unsigned)(1U << bsp_sdcard->log_bus_width));
    }
    return result;''')
if text != before:
    bsp.write_text(text, encoding='utf-8')
print(f'SDMMC profile: {sd_clock} MHz maximum, 1-bit wiring unchanged')

import runpy
runpy.run_path(str(root / 'tools/patch_s3_dma_pipeline.py'))
