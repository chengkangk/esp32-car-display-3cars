#include "CarPerf.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include <cstring>
#include <cstdio>
#include "CarMotionTrace.hpp"
#include "CarAutoProfile.hpp"
#include "esp_heap_caps.h"
#include <new>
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
CarAutoProfile *auto_profile = nullptr;
bool profile_dumping = false, profile_ready = false, profile_finishing = false;
uint32_t profile_gap_max = 0;
car_perf_distribution_t profile_distribution{};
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
extern "C" void car_perf_auto(unsigned reason) {
    portENTER_CRITICAL(&mux);
    switch (reason) {
    case 0: ++totals.auto_prepared; break;
    case 1: ++totals.auto_consumed; break;
    case 2: ++totals.auto_skipped; break;
    case 3: ++totals.auto_starved; break;
    }
    portEXIT_CRITICAL(&mux);
}
extern "C" void car_perf_auto_plan(uint32_t skipped, bool reused, bool discarded) {
    portENTER_CRITICAL(&mux);
    totals.auto_plan_skipped += skipped;
    totals.auto_input_reused += reused; totals.auto_input_discarded += discarded;
    portEXIT_CRITICAL(&mux);
}
extern "C" void car_perf_gui(bool partial) {
    portENTER_CRITICAL(&mux);
    if (partial) ++totals.gui_partial; else ++totals.gui_full;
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
        if (latest_panel_us) {
            const uint32_t gap = end - latest_panel_us;
            if (gap > 80000) ++totals.panel_long_gaps;
            if (auto_profile && auto_profile->active && gap > profile_gap_max) profile_gap_max = gap;
        }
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
extern "C" bool car_auto_profile_busy() {
    portENTER_CRITICAL(&mux);
    const bool busy = profile_dumping || profile_finishing || (auto_profile && auto_profile->active);
    portEXIT_CRITICAL(&mux); return busy;
}
extern "C" bool car_auto_profile_reset() {
    portENTER_CRITICAL(&mux);
    const bool allowed = !profile_dumping && !profile_finishing && (!auto_profile || !auto_profile->active);
    if (allowed) profile_ready = false;
    portEXIT_CRITICAL(&mux); return allowed;
}
extern "C" bool car_auto_profile_begin(uint32_t tick, uint32_t epoch, bool qoi, uint32_t view, int direction) {
    // Caller holds GUI lock, so begin and benchmark/codec control are serialized.
    if (car_auto_profile_busy()) return false;
    if (!auto_profile) {
        void *memory = heap_caps_malloc(sizeof(CarAutoProfile), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (!memory) return false;
        auto *created = new (memory) CarAutoProfile();
        portENTER_CRITICAL(&mux); auto_profile = created; portEXIT_CRITICAL(&mux);
    }
    car_perf_stats_t start{}; car_perf_measure_begin(&start);
    portENTER_CRITICAL(&mux);
    profile_ready = false; profile_gap_max = 0;
    auto_profile->begin(tick, epoch, qoi, view, direction, start);
    portEXIT_CRITICAL(&mux); return true;
}
extern "C" void car_auto_profile_tick(uint32_t tick, uint32_t epoch, bool qoi, uint32_t view, unsigned depth, bool valid) {
    portENTER_CRITICAL(&mux);
    bool finish = false;
    if (auto_profile && auto_profile->active) {
        if (auto_profile->observe(tick, epoch, qoi, view, depth, valid, totals, profile_gap_max)) {
            profile_gap_max = 0;
            finish = !auto_profile->active; profile_finishing = finish;
        }
    }
    portEXIT_CRITICAL(&mux);
    if (finish) {
        car_perf_stats_t end{};
        car_perf_measure_end(&profile_distribution, &end);
        portENTER_CRITICAL(&mux); profile_ready = true; profile_finishing = false; portEXIT_CRITICAL(&mux);
    }
}
extern "C" void car_auto_profile_cancel(uint32_t tick) {
    car_auto_profile_tick(tick, 0, false, 0, 0, false);
}
extern "C" bool car_auto_profile_dump() {
    portENTER_CRITICAL(&mux);
    const bool allowed = profile_ready && !profile_dumping && !profile_finishing && auto_profile && !auto_profile->active;
    if (allowed) profile_dumping = true;
    portEXIT_CRITICAL(&mux);
    if (!allowed) return false;
    // Frozen storage cannot be restarted until this USB-task dump finishes.
    const auto &p = *auto_profile;
    printf("\nAUTO_PROFILE BEGIN complete=%u format=%s epoch=%lu direction=%d rows=%u\n",
        unsigned(p.complete), p.qoi ? "QOI565" : "JPEG", (unsigned long)p.epoch, p.direction, p.count-1);
    for (unsigned i = 1; i < p.count; ++i) {
        const auto &a=p.rows[i-1], &b=p.rows[i]; const auto &x=a.totals, &y=b.totals;
        printf("AUTO_PROFILE t_ms=%lu span_ms=%lu from=%lu to=%lu depth_min=%u depth_max=%u frames=%lu reads=%lu read_us=%llu decode_us=%llu storage_bytes=%llu io_us=%llu crc_us=%llu prepared=%lu consumed=%lu skipped=%lu starved=%lu plan_skipped=%lu input_reused=%lu input_discarded=%lu full=%lu partial=%lu gap_max_us=%lu over80=%lu\n",
            (unsigned long)(b.tick-p.rows[0].tick), (unsigned long)(b.tick-a.tick), (unsigned long)a.view, (unsigned long)b.view,
            b.min_depth,b.max_depth,(unsigned long)(y.frames-x.frames),(unsigned long)(y.reads-x.reads),
            y.read_us-x.read_us,y.jpeg_us-x.jpeg_us,y.storage_bytes-x.storage_bytes,
            y.storage_io_us-x.storage_io_us,y.storage_crc_us-x.storage_crc_us,
            (unsigned long)(y.auto_prepared-x.auto_prepared),(unsigned long)(y.auto_consumed-x.auto_consumed),
            (unsigned long)(y.auto_skipped-x.auto_skipped),(unsigned long)(y.auto_starved-x.auto_starved),
            (unsigned long)(y.auto_plan_skipped-x.auto_plan_skipped),(unsigned long)(y.auto_input_reused-x.auto_input_reused),
            (unsigned long)(y.auto_input_discarded-x.auto_input_discarded),(unsigned long)(y.gui_full-x.gui_full),
            (unsigned long)(y.gui_partial-x.gui_partial), (unsigned long)b.gap_max,(unsigned long)(y.panel_long_gaps-x.panel_long_gaps));
    }
    printf("AUTO_PROFILE END p95_us=%lu p99_us=%lu max_us=%lu over80=%lu samples=%lu overflow=%lu\n",
        (unsigned long)profile_distribution.gap_p95_us,(unsigned long)profile_distribution.gap_p99_us,
        (unsigned long)profile_distribution.gap_max_us,(unsigned long)profile_distribution.gaps_over_80ms,
        (unsigned long)profile_distribution.samples,(unsigned long)profile_distribution.overflow);
    portENTER_CRITICAL(&mux); profile_dumping = false; portEXIT_CRITICAL(&mux); return true;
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
    printf("AUTO_BUFFER lifetime prepared=%lu consumed=%lu skipped=%lu starved=%lu\n",
        (unsigned long)storage.auto_prepared, (unsigned long)storage.auto_consumed,
        (unsigned long)storage.auto_skipped, (unsigned long)storage.auto_starved);
}
