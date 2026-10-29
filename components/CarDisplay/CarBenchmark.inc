// Included in CarDisplay.cpp inside esp_brookesia::apps. Diagnostic playback is
// bounded, USB-only, and restores the user's selected view and mode.
bool CarDisplay::benchmark(unsigned mode)
{
    if (mode && (car_auto_profile_busy() || _auto_codec_busy.load() || _auto_compare_pending.load())) return false;
    if (mode == 5 || mode > 9 || CarPack::installing.load()) return false;
    if((mode==6||mode==7||mode>=8)&&!_qoi_available.load())return false;
    if (!mode) { if (_benchmark.load()) endBenchmark(); return true; }
    if (!getSystem()) return false;
    if (getSystem()->getManager().getActiveApp() != this) {
        systems::base::Context::AppEventData event{getId(), systems::base::Context::AppEventType::START, nullptr};
        if (!getSystem()->sendAppEvent(&event)) return false;
    }
    if (!_root || _stop.load()) return false;
    _inertia.cancel(); _dragging = false; _touch_trace.store(false);
    if (_benchmark.load()) endBenchmark();
    if (mode == 1 && !_ram[0]) {
        for (unsigned n = 0; n < 2; ++n) {
            _ram[n] = new (std::nothrow) Frame();
            if (!_ram[n]) goto memory_error;
            auto *frame = _ram[n];
            frame->pixels = static_cast<uint8_t *>(heap_caps_aligned_alloc(16, 448 * 368 * 2, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
            if (!frame->pixels) goto memory_error;
            auto *pixels = reinterpret_cast<uint16_t *>(frame->pixels);
            for (unsigned y = 0; y < 368; ++y) for (unsigned x = 0; x < 448; ++x)
                pixels[y * 448 + x] = ((x / 32 + y / 32 + n) & 1) ? 0xffff : (n ? 0x07e0 : 0x001f);
            frame->image.header.magic = LV_IMAGE_HEADER_MAGIC;
            frame->image.header.cf = LV_COLOR_FORMAT_RGB565;
            frame->image.header.w = 448; frame->image.header.h = 368;
            frame->image.header.stride = 896; frame->image.data_size = 448 * 368 * 2;
            frame->image.data = frame->pixels;
        }
    }
    _auto_prepare_active.store(false);
    clearAutoReady();
    portENTER_CRITICAL(&_request_lock);
    _bench_saved = _selected; _bench_saved_motion = _tilt.load();
    _epoch.fetch_add(1);
    _benchmark.store(mode);
    _tilt.store(mode >= 8);
    _motion_rate_milli.store(mode >= 8 ? (mode == 8 ? 40000 : 80000) : 0);
    _tilt_request.store(_selected);
    portEXIT_CRITICAL(&_request_lock);
    _auto_control.reset(lv_tick_get());
    if (mode >= 8) car_motion_trace_begin(_epoch.load());
    else car_motion_trace_stop();
    showControls(false);
    _bench_start = lv_tick_get(); _bench_report = 0; _bench_presented = false;
    _bench_measure_start = 0;
    _bench_cache_base.store(_selected); _bench_cache_offset = 0; _bench_cache_step = 1;
    car_perf_snapshot(&_perf_start);
    lv_timer_set_period(_timer, mode >= 8 ? 16 : 1);
    lv_timer_set_period(lv_display_get_refr_timer(lv_display_get_default()), mode >= 8 ? 15 : 1);
    if (mode >= 2) requestFrame(_selected);
    ESP_LOGI(TAG, "PERF preparing %s; auto stop at 17s, touch/PWR cancels; internal_free=%lu largest_dma=%lu psram_free=%lu",
        benchmarkName(mode),
        static_cast<unsigned long>(heap_caps_get_free_size(MALLOC_CAP_INTERNAL)),
        static_cast<unsigned long>(heap_caps_get_largest_free_block(MALLOC_CAP_DMA)),
        static_cast<unsigned long>(heap_caps_get_free_size(MALLOC_CAP_SPIRAM)));
    return true;
memory_error:
    for (auto &frame : _ram) { freeFrame(frame); frame = nullptr; }
    return false;
}
void CarDisplay::reportPerformance(const char *mode, const car_perf_stats_t *cutoff)
{
    car_perf_stats_t current;
    if (cutoff) current = *cutoff;
    else car_perf_snapshot(&current);
    const uint32_t now = lv_tick_get(), frames = current.frames - _perf_previous.frames;
    const uint32_t reads = current.reads - _perf_previous.reads, decodes = current.decodes - _perf_previous.decodes;
    const double seconds = (now - _bench_report) / 1000.0;
    ESP_LOGI(TAG, "PERF mode=%s elapsed=%.3fs completed=%lu fps=%.2f tf_ms=%.3f jpeg_ms=%.3f qspi_ms=%.3f rotate_ms=%.3f refresh_ms=%.3f bytes=%llu strips=%lu errors=%lu reads=%lu decodes=%lu cache_hits=%lu cache_misses=%lu prefetches=%lu prefetch_cancelled=%lu decoder=%s",
        mode, seconds, static_cast<unsigned long>(frames), frames / seconds,
        reads ? (current.read_us - _perf_previous.read_us) / (1000.0 * reads) : 0,
        decodes ? (current.jpeg_us - _perf_previous.jpeg_us) / (1000.0 * decodes) : 0,
        frames ? (current.transfer_us - _perf_previous.transfer_us) / (1000.0 * frames) : 0,
        frames ? (current.rotate_us - _perf_previous.rotate_us) / (1000.0 * frames) : 0,
        frames ? (current.refresh_us - _perf_previous.refresh_us) / (1000.0 * frames) : 0,
        current.bytes - _perf_previous.bytes, static_cast<unsigned long>(current.strips - _perf_previous.strips),
        static_cast<unsigned long>(current.errors - _perf_previous.errors),
        static_cast<unsigned long>(reads), static_cast<unsigned long>(decodes),
        static_cast<unsigned long>(current.cache_hits - _perf_previous.cache_hits),
        static_cast<unsigned long>(current.cache_misses - _perf_previous.cache_misses),
        static_cast<unsigned long>(current.prefetches - _perf_previous.prefetches),
        static_cast<unsigned long>(current.prefetch_cancelled - _perf_previous.prefetch_cancelled), _using_qoi.load()?"QOI565":"JPEG");
    _perf_previous = current; _bench_report = now;
    ESP_LOGI(TAG, "MOTION READ consumed=%lu reused=%lu obsolete=%lu queued=%lu decode_skipped=%lu late=%lu",
        static_cast<unsigned long>(current.motion_reads), static_cast<unsigned long>(current.motion_reuses),
        static_cast<unsigned long>(current.motion_discards), static_cast<unsigned long>(current.motion_queue_discards),
        static_cast<unsigned long>(current.motion_decode_skips), static_cast<unsigned long>(current.motion_late_discards));
    ESP_LOGI(TAG, "TOUCH READ consumed=%lu reused=%lu obsolete=%lu",
        static_cast<unsigned long>(current.touch_reads), static_cast<unsigned long>(current.touch_reuses),
        static_cast<unsigned long>(current.touch_discards));
}
void CarDisplay::endBenchmark(bool completed)
{
    portENTER_CRITICAL(&_request_lock);
    const unsigned mode = _benchmark.exchange(0);
    if (mode) _tilt.store(false); // Reject real sensor submissions during restoration.
    portEXIT_CRITICAL(&_request_lock);
    if (!mode) return;
    car_motion_trace_stop();
    car_perf_stats_t current;
    car_perf_distribution_t timing{};
    if (_bench_measure_start) car_perf_measure_end(&timing, &current);
    else car_perf_snapshot(&current);
    if (_bench_report) reportPerformance(benchmarkName(mode), &current);
    const uint32_t measured_ms = _bench_measure_start ? lv_tick_get() - _bench_measure_start : 0;
    ESP_LOGI(TAG, "PERF END mode=%s status=%s measured_ms=%lu total_completed=%lu errors=%lu gap_p95_us=%lu refresh_p95_us=%lu samples=%lu overflow=%lu internal_free=%lu largest_dma=%lu psram_free=%lu cache_hits=%lu cache_misses=%lu prefetches=%lu prefetch_cancelled=%lu gap_p99_us=%lu gap_max_us=%lu gaps_over_80ms=%lu",
        benchmarkName(mode), completed && measured_ms >= 15500 ? "complete" : "cancelled",
        static_cast<unsigned long>(measured_ms),
        static_cast<unsigned long>(_bench_measure_start ? current.frames - _perf_start.frames : 0),
        static_cast<unsigned long>(_bench_measure_start ? current.errors - _perf_start.errors : 0),
        static_cast<unsigned long>(timing.gap_p95_us), static_cast<unsigned long>(timing.refresh_p95_us),
        static_cast<unsigned long>(timing.samples), static_cast<unsigned long>(timing.overflow),
        static_cast<unsigned long>(heap_caps_get_free_size(MALLOC_CAP_INTERNAL)),
        static_cast<unsigned long>(heap_caps_get_largest_free_block(MALLOC_CAP_DMA)),
        static_cast<unsigned long>(heap_caps_get_free_size(MALLOC_CAP_SPIRAM)),
        static_cast<unsigned long>(_bench_measure_start ? current.cache_hits - _perf_start.cache_hits : 0),
        static_cast<unsigned long>(_bench_measure_start ? current.cache_misses - _perf_start.cache_misses : 0),
        static_cast<unsigned long>(_bench_measure_start ? current.prefetches - _perf_start.prefetches : 0),
        static_cast<unsigned long>(_bench_measure_start ? current.prefetch_cancelled - _perf_start.prefetch_cancelled : 0),
        static_cast<unsigned long>(timing.gap_p99_us), static_cast<unsigned long>(timing.gap_max_us),
        static_cast<unsigned long>(timing.gaps_over_80ms));
    _stats_tick = lv_tick_get(); _displayed = 0;
    car_perf_snapshot(&_perf_previous);
    portENTER_CRITICAL(&_request_lock);
    _epoch.fetch_add(1); _selected = _bench_saved;
    _motion_rate_milli.store(0);
    _tilt.store(_bench_saved_motion); _tilt_request.store(_selected); _tilt_anchor.store(_selected); _tilt_session.fetch_add(1);
    queueFrameLocked(_selected);
    portEXIT_CRITICAL(&_request_lock);
    _auto_control.reset(lv_tick_get());
    if (_signal) xSemaphoreGive(_signal);
    lv_timer_set_period(_timer, 16);
    lv_timer_set_period(lv_display_get_refr_timer(lv_display_get_default()), 15);
    updateModeControls();
}
