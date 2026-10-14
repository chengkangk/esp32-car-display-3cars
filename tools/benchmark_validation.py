"""Accept only complete, error-free, matching-mode diagnostic runs."""
import re

NAMES = {1: 'RAM_RGB565', 2: 'SD_JPEG', 3: 'SD_JPEG_REVERSE', 4: 'SD_CACHE_BOUNCE'}
NAMES.update({6:'SD_QOI',7:'SD_QOI_REVERSE'})
NAMES.update({8:'MOTION_QOI_40',9:'MOTION_QOI_80'})


class Run:
    def __init__(self, mode):
        self.name = NAMES[mode]
        self.began = False
        self.window_seconds = 0.0
        self.window_frames = 0
        self.errors = 0
        self.result = None

    def consume(self, line):
        if any(marker in line.lower() for marker in
               ('task watchdog got triggered', 'guru meditation', 'stack overflow', 'assert failed',
                'material/decode error')):
            raise ValueError('Firmware runtime fault during benchmark')
        if f'PERF BEGIN mode={self.name} ' in line:
            if self.began:
                raise ValueError('Duplicate measurement start')
            self.began = True
        if f'PERF mode={self.name} ' in line:
            values = dict(re.findall(r'(\w+)=([^\s;]+)', line))
            if ('QOI' in self.name) and values.get('decoder') != 'QOI565':
                raise ValueError('QOI diagnostic fell back to JPEG')
            if not self.began:
                raise ValueError('Window before measurement start')
            self.window_seconds += float(values['elapsed'].rstrip('s'))
            self.window_frames += int(values['completed'])
            self.errors += int(values['errors'])
        if 'PERF END mode=' not in line:
            return False
        values = dict(re.findall(r'(\w+)=([^\s;]+)', line))
        if values.get('mode') != self.name:
            raise ValueError('Unexpected mode completion')
        if not self.began or values.get('status') != 'complete':
            raise ValueError('Benchmark cancelled or missing full measurement status')
        milliseconds = int(values.get('measured_ms', '0'))
        if milliseconds < 15500 or self.window_seconds < 15.5:
            raise ValueError('Measurement shorter than 15.5 seconds')
        if self.errors or int(values.get('errors', '-1')) != 0:
            raise ValueError('Read/decode errors during measurement')
        if int(values.get('overflow', '-1')) != 0:
            raise ValueError('Timing histogram overflow; P95 cannot be trusted')
        frames = int(values['total_completed'])
        if frames <= 0 or frames != self.window_frames:
            raise ValueError('Completion count does not match measurement windows')
        if int(values.get('samples', '-1')) != frames - 1:
            raise ValueError('P95 samples and completed frames use different measurement boundaries')
        if self.name == 'SD_CACHE_BOUNCE':
            hits, misses = int(values.get('cache_hits', '0')), int(values.get('cache_misses', '0'))
            if not hits or hits / (hits + misses) < 0.8:
                raise ValueError('Warm-cache diagnostic did not achieve 80% cache hits')
        self.result = {**values, 'fps': frames * 1000 / milliseconds}
        return True
