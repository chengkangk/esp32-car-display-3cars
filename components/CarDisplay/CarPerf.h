#pragma once
#include <stdint.h>
#include <stdbool.h>
#ifdef __cplusplus
extern "C" {
#endif
typedef struct {
    uint64_t read_us, jpeg_us, transfer_us, rotate_us, refresh_us, bytes;
    uint32_t reads, decodes, strips, frames, errors;
    uint32_t cache_hits, cache_misses, prefetches, prefetch_cancelled;
    uint32_t motion_reads, motion_reuses, motion_discards;
    uint32_t motion_queue_discards, motion_decode_skips, motion_late_discards;
    uint32_t touch_reads, touch_reuses, touch_discards;
} car_perf_stats_t;
void car_perf_read(uint32_t us, bool ok);
void car_perf_jpeg(uint32_t us, bool ok);
void car_perf_flush_begin(bool last, uint32_t pixels);
void car_perf_flush_begin_at(bool last, uint32_t pixels, uint32_t start_us);
void car_perf_flush_failed(void);
void car_perf_flush_submit(uint32_t rotate_us);
void car_perf_flush_done(void);
void car_perf_snapshot(car_perf_stats_t *out);
void car_perf_panel_snapshot(uint32_t *frames, uint32_t *last_panel_us);
void car_perf_cache(bool hit);
void car_perf_prefetch(bool cancelled);
void car_perf_motion_read(bool useful, bool reused);
typedef enum { CAR_MOTION_QUEUED, CAR_MOTION_BEFORE_DECODE, CAR_MOTION_AFTER_DECODE } car_motion_drop_stage_t;
void car_perf_motion_drop(car_motion_drop_stage_t stage);
void car_perf_touch_read(bool useful, bool reused);
typedef struct {
    uint32_t gap_p95_us, refresh_p95_us, samples, overflow;
    uint32_t gap_p99_us, gap_max_us, gaps_over_80ms;
} car_perf_distribution_t;
void car_perf_measure_begin(car_perf_stats_t *start);
void car_perf_measure_end(car_perf_distribution_t *out, car_perf_stats_t *end);
typedef enum {
    CAR_TRACE_SAMPLE = 1, CAR_TRACE_TARGET, CAR_TRACE_READ_BEGIN, CAR_TRACE_READ_END,
    CAR_TRACE_DECODE, CAR_TRACE_PUBLISH, CAR_TRACE_GUI, CAR_TRACE_PANEL,
    CAR_TRACE_DROP, CAR_TRACE_REPLACED, CAR_TRACE_FLUSH_BEGIN,
    CAR_TRACE_AUTO_PLAN // detail: presentation deadline in lv_tick milliseconds
} car_trace_stage_t;
void car_motion_trace_begin(uint32_t epoch);
void car_touch_trace_begin(uint32_t epoch);
void car_motion_trace_stop(void);
void car_motion_trace_record(car_trace_stage_t stage, uint32_t index, uint32_t epoch, uint32_t detail);
// USB-task only: freeze a bounded snapshot, then print outside every GUI/ISR lock.
void car_motion_trace_dump(void);
#ifdef __cplusplus
}
#endif
