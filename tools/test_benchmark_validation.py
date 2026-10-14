import unittest
from benchmark_validation import Run


class Validation(unittest.TestCase):
    def begin(self):
        run = Run(1)
        run.consume('PERF BEGIN mode=RAM_RGB565 warmup=1000ms measurement=16000ms')
        for n in range(4):
            run.consume('PERF mode=RAM_RGB565 elapsed=4.000s completed=100 errors=0')
        return run

    def end(self, **changes):
        fields = dict(mode='RAM_RGB565', status='complete', measured_ms=16000,
                      total_completed=400, samples=399, errors=0, overflow=0)
        fields.update(changes)
        return 'PERF END ' + ' '.join(f'{key}={value}' for key, value in fields.items())

    def test_complete(self):
        run = self.begin()
        self.assertTrue(run.consume(self.end()))
        self.assertEqual(run.result['fps'], 25)

    def test_reject_cancelled_short_wrong_mode_errors_and_count(self):
        for changes in [dict(status='cancelled'), dict(measured_ms=500),
                        dict(mode='SD_JPEG'), dict(errors=1), dict(overflow=1),
                        dict(total_completed=399), dict(samples=400)]:
            with self.subTest(changes=changes), self.assertRaises(ValueError):
                self.begin().consume(self.end(**changes))

    def test_no_warmup_and_old_logs(self):
        with self.assertRaises(ValueError):
            Run(1).consume(self.end())
        with self.assertRaises(ValueError):
            self.begin().consume('PERF END mode=RAM_RGB565 total_completed=400')

    def test_runtime_fault(self):
        for message in ['E (123) task_wdt: Task watchdog got triggered.',
                        'E (123) car_app: Material/decode error: ESP_ERR_NOT_FOUND']:
            with self.subTest(message=message), self.assertRaises(ValueError):
                self.begin().consume(message)

    def test_warm_cache_required(self):
        for hits, misses, accept in [(400, 0, True), (0, 400, False), (300, 100, False)]:
            run = Run(4)
            run.consume('PERF BEGIN mode=SD_CACHE_BOUNCE warmup=1000ms measurement=16000ms')
            run.consume('PERF mode=SD_CACHE_BOUNCE elapsed=16.000s completed=400 errors=0')
            end = self.end(mode='SD_CACHE_BOUNCE', cache_hits=hits, cache_misses=misses)
            if accept:
                self.assertTrue(run.consume(end))
            else:
                with self.assertRaises(ValueError): run.consume(end)

    def test_motion_requires_qoi_and_complete_physical_refreshes(self):
        for mode, name in [(8, 'MOTION_QOI_40'), (9, 'MOTION_QOI_80')]:
            run = Run(mode)
            run.consume(f'PERF BEGIN mode={name} warmup=1000ms measurement=16000ms')
            with self.assertRaises(ValueError):
                run.consume(f'PERF mode={name} elapsed=16.000s completed=400 errors=0 decoder=JPEG')
            run.consume(f'PERF mode={name} elapsed=16.000s completed=400 errors=0 decoder=QOI565')
            self.assertTrue(run.consume(self.end(mode=name)))
            self.assertEqual(run.result['fps'], 25)


if __name__ == '__main__':
    unittest.main()
