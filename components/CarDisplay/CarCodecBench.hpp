#pragma once
// Diagnostic only; runs on the decode worker, never while holding a GUI lock.
void car_codec_bench(bool (*cancel)(void *), void *context, const char *directory = "/sdcard/cars");
bool car_qoi_prepare(bool (*cancel)(void *), void *context, const char *directory = "/sdcard/cars");
bool car_qoi_verify(bool (*cancel)(void *), void *context, const char *directory = "/sdcard/cars");
