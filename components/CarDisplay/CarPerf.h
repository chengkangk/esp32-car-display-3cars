#pragma once
#include <stdint.h>
#include <stdbool.h>
#ifdef __cplusplus
extern "C" {
#endif
typedef struct {
    uint64_t read_us, jpeg_us, transfer_us, rotate_us, refresh_us, bytes;
    uint64_t storage_seek_us, storage_io_us, storage_copy_us, storage_crc_us, storage_bytes;
    uint32_t storage_frames, storage_calls, storage_errors;
    uint32_t storage_read_max_us;
    uint32_t work_read_rejected, work_decode_rejected, work_duplicate, work_replaced, work_gui_rejected;
    uint32_t reads, decodes, strips, frames, errors;
    uint32_t cache_hits, cache_misses, prefetches, prefetch_cancelled;
    uint32_t motion_reads, motion_reuses, motion_discards;
    uint32_t motion_queue_discards, motion_decode_skips, motion_late_discards;
    uint32_t touch_reads, touch_reuses, touch_discards;
    uint32_t auto_prepared, auto_consumed, auto_skipped, auto_starved;
    uint32_t auto_plan_skipped, auto_input_reused, auto_input_discarded;
    uint32_t gui_full, gui_partial, panel_long_gaps;
} car_perf_stats_t;
void car_perf_read(uint32_t us, bool ok);
// 0: read rejected, 1: decoded result rejected, 2: duplicate,
// 3: pending replaced, 4: GUI rejected. Cumulative normal-playback work counts.
void car_perf_work(unsigned reason);
// 0: queued complete frame, 1: consumed, 2: overdue frame skipped,
// 3: start of an empty-queue episode after the next presentation became due.
void car_perf_auto(unsigned reason);
void car_perf_auto_plan(uint32_t skipped, bool reused, bool discarded);
void car_perf_gui(bool partial);
bool car_auto_profile_begin(uint32_t tick, uint32_t epoch, bool qoi, uint32_t view, int direction);
void car_auto_profile_tick(uint32_t tick, uint32_t epoch, bool qoi, uint32_t view, unsigned depth, bool valid);
void car_auto_profile_cancel(uint32_t tick);
bool car_auto_profile_busy(void);
bool car_auto_profile_reset(void);
// USB task only; rejects an active run, prints a frozen completed/cancelled run.
bool car_auto_profile_dump(void);
void car_perf_storage(uint32_t seek_us, uint32_t io_us, uint32_t copy_us,
                      uint32_t crc_us, uint32_t bytes, uint32_t calls, bool ok);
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
