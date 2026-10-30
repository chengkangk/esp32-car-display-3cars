#include "CarPerf.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include <cstring>
#include <cstdio>
#include "CarMotionTrace.hpp"
namespace {
portMUX_TYPE mux = portMUX_INITIALIZER_UNLOCKED;
portMUX_TYPE trace_mux = portMUX_INITIALIZER_UNLOCKED;
CarMotionTrace motion_trace;
car_perf_stats_t totals{};
uint32_t strip_start = 0, submit_start = 0, refresh_start = 0;
bool last_strip = false, refreshing = false;
// 1 ms upper-bound buckets: no allocation, sorting or logs in the DMA ISR.
uint16_t gaps[1024]{}, refreshes[1024]{};
uint32_t last_frame = 0, gap_samples = 0, refresh_samples = 0, overflow = 0;
uint32_t latest_panel_us = 0;
uint32_t gap_max = 0, gaps_over_80ms = 0;
bool measuring = false;
void sample(uint16_t *hist, uint32_t us) {
    uint32_t bucket = (us + 999) / 1000;
    if (bucket > 1023) { bucket = 1023; ++overflow; }
    if (hist[bucket] < UINT16_MAX) ++hist[bucket];
}
uint32_t percentile(const uint16_t *hist, uint32_t count, unsigned percent) {
    if (!count) return 0;
    const uint32_t rank = (count * percent + 99) / 100;
    uint32_t sum = 0;
    for (uint32_t i = 0; i < 1024; ++i) if ((sum += hist[i]) >= rank) return i * 1000;
    return 1023000;
}
uint32_t now() { return static_cast<uint32_t>(esp_timer_get_time()); }
}
extern "C" void car_perf_storage(uint32_t seek_us, uint32_t io_us, uint32_t copy_us,
                                  uint32_t crc_us, uint32_t bytes, uint32_t calls, bool ok) {
    portENTER_CRITICAL(&mux);
    totals.storage_seek_us += seek_us; totals.storage_io_us += io_us;
    totals.storage_copy_us += copy_us; totals.storage_crc_us += crc_us;
    totals.storage_bytes += bytes; totals.storage_calls += calls; ++totals.storage_frames;
    if (!ok) ++totals.storage_errors;
    const uint32_t elapsed = seek_us + io_us + copy_us + crc_us;
    if (elapsed > totals.storage_read_max_us) totals.storage_read_max_us = elapsed;
    portEXIT_CRITICAL(&mux);
}
extern "C" void car_perf_read(uint32_t us, bool ok) {
    portENTER_CRITICAL(&mux); totals.read_us += us; ++totals.reads;
    if (!ok) ++totals.errors;
    portEXIT_CRITICAL(&mux);
}
extern "C" void car_perf_work(unsigned reason) {
    portENTER_CRITICAL(&mux);
    switch (reason) {
    case 0: ++totals.work_read_rejected; break;
    case 1: ++totals.work_decode_rejected; break;
    case 2: ++totals.work_duplicate; break;
    case 3: ++totals.work_replaced; break;
    case 4: ++totals.work_gui_rejected; break;
    }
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
    if (!refreshing) {
        refresh_start = strip_start; refreshing = true;
        portENTER_CRITICAL(&trace_mux);
        motion_trace.record(start_us, CAR_TRACE_FLUSH_BEGIN, 0, motion_trace.epoch(), 0);
        portEXIT_CRITICAL(&trace_mux);
    }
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
        latest_panel_us = end;
        if (measuring) {
            sample(refreshes, end - refresh_start); ++refresh_samples;
            if (last_frame) {
                const uint32_t gap = end - last_frame;
                sample(gaps, gap); ++gap_samples;
                if (gap > gap_max) gap_max = gap;
                if (gap > 80000) ++gaps_over_80ms;
            }
            last_frame = end;
        }
        portENTER_CRITICAL_ISR(&trace_mux);
        motion_trace.record(end, CAR_TRACE_PANEL, 0, motion_trace.epoch(), 0);
        portEXIT_CRITICAL_ISR(&trace_mux);
    }
    portEXIT_CRITICAL_ISR(&mux);
}
extern "C" void car_perf_snapshot(car_perf_stats_t *out) {
    portENTER_CRITICAL(&mux); *out = totals; portEXIT_CRITICAL(&mux);
}
extern "C" void car_perf_panel_snapshot(uint32_t *frames, uint32_t *last_panel_us) {
    portENTER_CRITICAL(&mux);
    *frames = totals.frames; *last_panel_us = latest_panel_us;
    portEXIT_CRITICAL(&mux);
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
    gap_max = gaps_over_80ms = 0;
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
    out->gap_max_us = gap_max; out->gaps_over_80ms = gaps_over_80ms;
    portEXIT_CRITICAL(&mux);
    out->gap_p95_us = percentile(gaps, ngap, 95);
    out->gap_p99_us = percentile(gaps, ngap, 99);
    out->refresh_p95_us = percentile(refreshes, nrefresh, 95);
}
extern "C" void car_motion_trace_begin(uint32_t epoch) {
    portENTER_CRITICAL(&trace_mux); motion_trace.begin(epoch); portEXIT_CRITICAL(&trace_mux);
}
extern "C" void car_touch_trace_begin(uint32_t epoch) {
    portENTER_CRITICAL(&trace_mux); motion_trace.begin(epoch, false); portEXIT_CRITICAL(&trace_mux);
}
extern "C" void car_motion_trace_stop() {
    portENTER_CRITICAL(&trace_mux); motion_trace.stop(); portEXIT_CRITICAL(&trace_mux);
}
extern "C" void car_motion_trace_record(car_trace_stage_t stage, uint32_t index, uint32_t epoch, uint32_t detail) {
    const uint32_t stamp = now();
    portENTER_CRITICAL(&trace_mux);
    motion_trace.record(stamp, stage, index, epoch, detail);
    portEXIT_CRITICAL(&trace_mux);
}
extern "C" void car_motion_trace_dump() {
    CarMotionTrace snapshot;
    portENTER_CRITICAL(&trace_mux);
    motion_trace.stop(); snapshot = motion_trace;
    portEXIT_CRITICAL(&trace_mux);
    printf("\nMTRACE BEGIN epoch=%lu count=%u captured=%u gap_us=%lu overwritten=%u\n",
        (unsigned long)snapshot.epoch(), snapshot.size(), static_cast<unsigned>(snapshot.captured()),
        (unsigned long)snapshot.gap(), snapshot.overwritten());
    for (unsigned i = 0; i < snapshot.size(); ++i) {
        const auto e = snapshot.event(i);
        printf("MTRACE t=%lu stage=%lu index=%lu detail=%lu\n", (unsigned long)e.us,
            (unsigned long)e.stage, (unsigned long)e.index, (unsigned long)e.detail);
    }
    printf("MTRACE END\n");
    // Lifetime counters survive ring overwrites. Subtract two snapshots for a
    // full normal-playback window; max is lifetime, not a window percentile.
    car_perf_stats_t storage{};
    car_perf_snapshot(&storage);
    printf("PROFILE snapshot_us=%lu panel_completed=%lu decodes=%lu touch_read_discarded=%lu prefetches=%lu prefetch_cancelled=%lu\n",
        (unsigned long)now(), (unsigned long)storage.frames, (unsigned long)storage.decodes,
        (unsigned long)storage.touch_discards, (unsigned long)storage.prefetches,
        (unsigned long)storage.prefetch_cancelled);
    printf("STORAGE lifetime frames=%lu calls=%lu bytes=%llu seek_us=%llu io_us=%llu copy_us=%llu crc_us=%llu max_sum_us=%lu errors=%lu\n",
        (unsigned long)storage.storage_frames, (unsigned long)storage.storage_calls,
        storage.storage_bytes, storage.storage_seek_us, storage.storage_io_us,
        storage.storage_copy_us, storage.storage_crc_us,
        (unsigned long)storage.storage_read_max_us, (unsigned long)storage.storage_errors);
    printf("WORK lifetime read_rejected=%lu decode_rejected=%lu duplicate=%lu replaced=%lu gui_rejected=%lu\n",
        (unsigned long)storage.work_read_rejected, (unsigned long)storage.work_decode_rejected,
        (unsigned long)storage.work_duplicate, (unsigned long)storage.work_replaced,
        (unsigned long)storage.work_gui_rejected);
}
