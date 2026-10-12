"""Optional two-scratch SPI pipeline for the reviewed LVGL port 2.9.0.

Only pixel preparation overlaps DMA. Drain the previous transfer before CASET /
RASET / RAMWR; acknowledge LVGL early only for copied, non-final strips.
The final strip remains completion-owned and bounds every refresh/rotation.
"""
from pathlib import Path
import json
root = Path(__file__).resolve().parents[1]
source = root / 'firmware/s3-car-app/managed_components/espressif__esp_lvgl_port/src/lvgl9/esp_lvgl_port_disp.c'
text = source.read_text(encoding='utf-8')
requested = bool(json.loads((root / 'tools/s3_performance_profile.json').read_text()).get('dual_dma', False))
if '/* CAR_DMA_PIPELINE */' not in text:
    anchor = '    uint8_t                   *oled_buffer;'
    assert text.count(anchor) == 1
    text = text.replace(anchor, '''    /* CAR_DMA_PIPELINE */
    void *car_dma_spare;
    size_t car_dma_bytes;
    bool car_dma_pending;       /* GUI-owned; cleared only after taking completion */
    volatile bool car_early_ready; /* stable from submit until completion ISR */
''' + anchor)
    anchor = 'static void lvgl_port_flush_callback(lv_display_t *drv, const lv_area_t *area, uint8_t *color_map);'
    helper = '''#define CAR_REQUEST_DUAL_DMA 0
static void car_spi_drain(lvgl_port_display_ctx_t *ctx)
{
    if (ctx->car_dma_pending) {
        xSemaphoreTake(ctx->trans_sem, portMAX_DELAY);
        ctx->car_dma_pending = false;
    }
}

/* Called under the display lock AFTER Wi-Fi, launcher and USB tasks allocate.
 * Allocation failure keeps the proven single-scratch implementation. */
bool car_spi_pipeline_enable(lv_display_t *disp)
{
    lvgl_port_display_ctx_t *ctx = lv_display_get_driver_data(disp);
    if (CAR_REQUEST_DUAL_DMA && ctx->disp_type == LVGL_PORT_DISP_TYPE_OTHER &&
        ctx->draw_buffs[2] && !ctx->car_dma_spare &&
        heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT) >= ctx->car_dma_bytes + 32768) {
        void *spare = heap_caps_malloc(ctx->car_dma_bytes, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
        if (spare && heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT) >= 32768 &&
            heap_caps_get_largest_free_block(MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL) >= 16384) {
            /* Fence a last single-buffer transfer before changing ownership. */
            car_spi_drain(ctx);
            ctx->car_dma_spare = spare;
        } else {
            free(spare);
        }
    }
    ESP_LOGI(TAG, "Car DMA pipeline: requested=%d active=%d scratch_bytes=%u internal_free=%u largest_dma=%u",
             CAR_REQUEST_DUAL_DMA, ctx->car_dma_spare != NULL, (unsigned)ctx->car_dma_bytes,
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT),
             (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL));
    return ctx->car_dma_spare != NULL;
}
extern void car_perf_flush_begin_at(bool last, uint32_t pixels, uint32_t start_us);
extern void car_perf_flush_failed(void);

'''
    text = text.replace(anchor, helper + anchor)
    # Forward declaration is necessary because flush-wait appears first.
    text = text.replace('/* CAR_SPI_WAIT:', 'static void car_spi_drain(lvgl_port_display_ctx_t *ctx);\n\n/* CAR_SPI_WAIT:', 1)
    text = text.replace('    xSemaphoreTake(ctx->trans_sem, portMAX_DELAY);\n}\n\n#define CAR_REQUEST',
                        '    car_spi_drain(ctx);\n}\n\n#define CAR_REQUEST', 1)
    anchor = '        disp_ctx->draw_buffs[2] = heap_caps_malloc(buffer_size * color_bytes, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);'
    assert text.count(anchor) == 1
    text = text.replace(anchor, '        disp_ctx->car_dma_bytes = buffer_size * color_bytes;\n' + anchor)
    # Both remove and allocation-error cleanup own the second allocation.
    text = text.replace('    if (disp_ctx->oled_buffer) {', '    free(disp_ctx->car_dma_spare);\n    if (disp_ctx->oled_buffer) {', 1)
    text = text.replace('        if (disp_ctx->oled_buffer) {', '        free(disp_ctx->car_dma_spare);\n        if (disp_ctx->oled_buffer) {', 1)
    text = text.replace('    lvgl_port_lock(0);\n    lv_disp_remove(disp);',
                        '    lvgl_port_lock(0);\n    if (disp_ctx->car_dma_spare) car_spi_drain(disp_ctx);\n    lv_disp_remove(disp);', 1)
    # No callback may acknowledge a draw buffer twice.
    anchor = '    lv_disp_flush_ready(disp_drv);\n    return wake == pdTRUE;'
    assert text.count(anchor) == 1
    text = text.replace(anchor, '    if (!ctx->car_early_ready) lv_disp_flush_ready(disp_drv);\n    return wake == pdTRUE;')
    anchor = '    xSemaphoreTake(disp_ctx->trans_sem, 0); // discard a completed previous transfer\n    car_perf_flush_begin(lv_display_flush_is_last(drv), lv_area_get_size(area));'
    assert text.count(anchor) == 1
    text = text.replace(anchor, '''    const bool car_pipeline = disp_ctx->car_dma_spare != NULL;
    const bool car_last = lv_display_flush_is_last(drv);
    const uint32_t car_pixels = lv_area_get_size(area);
    if (car_pipeline) {
        void *next = disp_ctx->car_dma_spare;
        disp_ctx->car_dma_spare = disp_ctx->draw_buffs[2];
        disp_ctx->draw_buffs[2] = next;
    } else {
        car_spi_drain(disp_ctx);
        car_perf_flush_begin(car_last, car_pixels);
    }''')
    anchor = '    car_perf_flush_submit((uint32_t)(esp_timer_get_time() - car_rotate_start));'
    assert text.count(anchor) == 1
    text = text.replace(anchor, '''    const uint32_t car_prepare_us = (uint32_t)(esp_timer_get_time() - car_rotate_start);
    if (car_pipeline) {
        /* Prepare into the OTHER scratch first. The old scratch remains DMA-owned.
         * CASET/RASET are synchronous commands: never interleave them with RAMWR. */
        car_spi_drain(disp_ctx);
        car_perf_flush_begin_at(car_last, car_pixels, (uint32_t)car_rotate_start);
        disp_ctx->car_early_ready = !car_last;
    }
    disp_ctx->car_dma_pending = disp_ctx->disp_type == LVGL_PORT_DISP_TYPE_OTHER;
    car_perf_flush_submit(car_prepare_us);''')
    anchor = '        esp_lcd_panel_draw_bitmap(disp_ctx->panel_handle, offsetx1, offsety1, offsetx2 + 1, offsety2 + 1, color_map);'
    assert text.count(anchor) == 1
    text = text.replace(anchor, '''        esp_err_t car_result = esp_lcd_panel_draw_bitmap(disp_ctx->panel_handle, offsetx1, offsety1, offsetx2 + 1, offsety2 + 1, color_map);
        if (car_result != ESP_OK) {
            disp_ctx->car_dma_pending = false;
            car_perf_flush_failed();
            ESP_LOGE(TAG, "Car display submit failed: %s", esp_err_to_name(car_result));
            lv_disp_flush_ready(drv);
            return;
        }
        if (car_pipeline && !car_last) {
            /* Pixels are now in internal scratch; LVGL may reuse its PSRAM source.
             * Final strips always wait for the physical completion callback. */
            lv_disp_flush_ready(drv);
        }''')
    source.write_text(text, encoding='utf-8')
text = source.read_text(encoding='utf-8')
text = text.replace('#define CAR_REQUEST_DUAL_DMA 0', f'#define CAR_REQUEST_DUAL_DMA {int(requested)}') if requested else text.replace('#define CAR_REQUEST_DUAL_DMA 1', '#define CAR_REQUEST_DUAL_DMA 0')
if text != source.read_text(encoding='utf-8'):
    source.write_text(text, encoding='utf-8')
print(f'Dual DMA pipeline requested={requested}; post-startup allocation with single-buffer fallback')
