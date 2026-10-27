#include "CarPerf.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include <cstring>
namespace {
portMUX_TYPE mux = portMUX_INITIALIZER_UNLOCKED;
car_perf_stats_t totals{};
uint32_t strip_start = 0, submit_start = 0, refresh_start = 0;
bool last_strip = false, refreshing = false;
// 1 ms upper-bound buckets: no allocation, sorting or logs in the DMA ISR.
uint16_t gaps[1024]{}, refreshes[1024]{};
uint32_t last_frame = 0, gap_samples = 0, refresh_samples = 0, overflow = 0;
bool measuring = false;
void sample(uint16_t *hist, uint32_t us) {
    uint32_t bucket = (us + 999) / 1000;
    if (bucket > 1023) { bucket = 1023; ++overflow; }
    if (hist[bucket] < UINT16_MAX) ++hist[bucket];
}
uint32_t p95(const uint16_t *hist, uint32_t count) {
    if (!count) return 0;
    const uint32_t rank = (count * 95 + 99) / 100;
    uint32_t sum = 0;
    for (uint32_t i = 0; i < 1024; ++i) if ((sum += hist[i]) >= rank) return i * 1000;
    return 1023000;
}
uint32_t now() { return static_cast<uint32_t>(esp_timer_get_time()); }
}
extern "C" void car_perf_read(uint32_t us, bool ok) {
    portENTER_CRITICAL(&mux); totals.read_us += us; ++totals.reads;
    if (!ok) ++totals.errors;
    portEXIT_CRITICAL(&mux);
}
extern "C" void car_perf_jpeg(uint32_t us, bool ok) {
    portENTER_CRITICAL(&mux); totals.jpeg_us += us; ++totals.decodes;
    if (!ok) ++totals.errors;
    portEXIT_CRITICAL(&mux);
}
extern "C" void car_perf_flush_begin(bool last, uint32_t pixels) {
    car_perf_flush_begin_at(last, pixels, now());
}
extern "C" void car_perf_flush_begin_at(bool last, uint32_t pixels, uint32_t start_us) {
    portENTER_CRITICAL(&mux);
    strip_start = start_us; last_strip = last;
    if (!refreshing) { refresh_start = strip_start; refreshing = true; }
    totals.bytes += pixels * 2;
    portEXIT_CRITICAL(&mux);
}
extern "C" void car_perf_flush_submit(uint32_t us) {
    portENTER_CRITICAL(&mux); totals.rotate_us += us; submit_start = now(); portEXIT_CRITICAL(&mux);
}
extern "C" void car_perf_flush_failed() {
    portENTER_CRITICAL(&mux);
    ++totals.errors; refreshing = false;
    portEXIT_CRITICAL(&mux);
}
extern "C" void car_perf_flush_done() {
    portENTER_CRITICAL_ISR(&mux);
    const uint32_t end = now(); totals.transfer_us += end - submit_start; ++totals.strips;
    if (last_strip) {
        totals.refresh_us += end - refresh_start; ++totals.frames; refreshing = false;
        if (measuring) {
            sample(refreshes, end - refresh_start); ++refresh_samples;
            if (last_frame) { sample(gaps, end - last_frame); ++gap_samples; }
            last_frame = end;
        }
    }
    portEXIT_CRITICAL_ISR(&mux);
}
extern "C" void car_perf_snapshot(car_perf_stats_t *out) {
    portENTER_CRITICAL(&mux); *out = totals; portEXIT_CRITICAL(&mux);
}
extern "C" void car_perf_cache(bool hit) {
    portENTER_CRITICAL(&mux);
    if (hit) ++totals.cache_hits; else ++totals.cache_misses;
    portEXIT_CRITICAL(&mux);
}
extern "C" void car_perf_prefetch(bool cancelled) {
    portENTER_CRITICAL(&mux);
    if (cancelled) ++totals.prefetch_cancelled; else ++totals.prefetches;
    portEXIT_CRITICAL(&mux);
}
extern "C" void car_perf_motion_read(bool useful, bool reused) {
    portENTER_CRITICAL(&mux);
    if (useful) { ++totals.motion_reads; if (reused) ++totals.motion_reuses; }
    else ++totals.motion_discards;
    portEXIT_CRITICAL(&mux);
}
extern "C" void car_perf_motion_drop(car_motion_drop_stage_t stage) {
    portENTER_CRITICAL(&mux);
    if (stage == CAR_MOTION_QUEUED) ++totals.motion_queue_discards;
    else if (stage == CAR_MOTION_BEFORE_DECODE) ++totals.motion_decode_skips;
    else ++totals.motion_late_discards;
    portEXIT_CRITICAL(&mux);
}
extern "C" void car_perf_touch_read(bool useful, bool reused) {
    portENTER_CRITICAL(&mux);
    if (useful) { ++totals.touch_reads; if (reused) ++totals.touch_reuses; }
    else ++totals.touch_discards;
    portEXIT_CRITICAL(&mux);
}
extern "C" void car_perf_measure_begin(car_perf_stats_t *start) {
    portENTER_CRITICAL(&mux);
    memset(gaps, 0, sizeof(gaps)); memset(refreshes, 0, sizeof(refreshes));
    last_frame = gap_samples = refresh_samples = overflow = 0; measuring = true;
    *start = totals;
    portEXIT_CRITICAL(&mux);
}
extern "C" void car_perf_measure_end(car_perf_distribution_t *out, car_perf_stats_t *end) {
    portENTER_CRITICAL(&mux);
    measuring = false;
    *end = totals;
    // ISR no longer writes these histograms; only the GUI starts/ends a run.
    const uint32_t ngap = gap_samples, nrefresh = refresh_samples;
    out->samples = ngap; out->overflow = overflow;
    portEXIT_CRITICAL(&mux);
    out->gap_p95_us = p95(gaps, ngap); out->refresh_p95_us = p95(refreshes, nrefresh);
}
