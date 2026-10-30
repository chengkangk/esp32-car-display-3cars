"""Install the custom neon digital Clock face into the ignored upstream tree."""
from pathlib import Path
import shutil
import re
import subprocess
import sys
import json

root = Path(__file__).resolve().parents[1]
component = root / 'vendor/ESP32-S3-Touch-AMOLED-1.8/firmware/brookesia/components/Clock'
template = root / 'tools/s3_clock'
config = json.loads((template / 'animation.json').read_text(encoding='utf-8'))
generated_config = template / 'ClockAnimationConfig.hpp'
if not generated_config.is_file() or any(
    marker not in generated_config.read_text(encoding='utf-8')
    for marker in (f"// config: {json.dumps(config, sort_keys=True)}",
                   f"FRAME_COUNT = {config['frame_count']};", f"PERIOD_MS = {config['period_ms']};")
):
    raise SystemExit('Clock configuration changed: run tools/generate_s3_clock_frames.py before building')

subprocess.run(
    [sys.executable, str(root / 'tools/generate_s3_clock_digits.py')],
    check=True,
)

frame_files = sorted(path.name for path in template.glob('clock_frame_*.rgb565'))
if not frame_files:
    raise FileNotFoundError('Clock frame generator produced no embedded RGB565 resources')

for name in ('Clock.cpp', 'Clock.hpp', 'ClockDigitsFont.c',
             'ClockAnimationConfig.hpp', 'ClockFrameDeclarations.inc', 'ClockFrameSequence.inc', *frame_files):
    source = template / name
    target = component / name
    if not source.is_file():
        raise FileNotFoundError(f'Required Clock source asset is missing: {source}')
    if not target.exists() or target.read_bytes() != source.read_bytes():
        shutil.copyfile(source, target)

cmake = component / 'CMakeLists.txt'
text = cmake.read_text(encoding='utf-8')
original_text = text
if '"ClockDigitsFont.c"' not in text:
    old_sources = 'SRCS "Clock.cpp"'
    assert text.count(old_sources) == 1, f'Unexpected Clock component sources in {cmake}'
    text = text.replace(old_sources, 'SRCS "Clock.cpp" "ClockDigitsFont.c"')
embed_files = '    EMBED_FILES ' + ' '.join(f'"{name}"' for name in frame_files)
if '"clock_frame_00.rgb565"' not in text:
    old_sources = '    SRCS "Clock.cpp" "ClockDigitsFont.c"'
    assert text.count(old_sources) == 1, f'Unexpected Clock component sources in {cmake}'
    text = text.replace(old_sources, old_sources + '\n' + embed_files)
else:
    pattern = r'(?m)^\s*EMBED_FILES[^\n]*"clock_frame_00\.rgb565"[^\n]*'
    text, count = re.subn(pattern, lambda _: embed_files, text)
    assert count == 1, f'Unexpected Clock embedded resources in {cmake}'
if 'REQUIRES brookesia_core rtc_service system_status CarDisplay' not in text:
    old = 'REQUIRES brookesia_core rtc_service system_status'
    assert text.count(old) == 1, f'Unexpected Clock component dependencies in {cmake}'
    text = text.replace(old, 'REQUIRES brookesia_core rtc_service system_status CarDisplay')
if text != original_text:
    cmake.write_text(text, encoding='utf-8')

print('Custom Clock face, slideshow frames, slanted digits, and battery snapshot dependency ready')
