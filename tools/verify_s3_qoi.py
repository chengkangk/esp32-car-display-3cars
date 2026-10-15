"""Read-only board-side comparison of every companion frame against JPEG."""
import argparse
import json
import re
import time
from pathlib import Path
from install_s3_sd_material import Installer

p = argparse.ArgumentParser(description=__doc__)
p.add_argument('--port', default='COM4')
p.add_argument('--output', type=Path, required=True)
p.add_argument('--expected-frames', type=int, default=720)
a = p.parse_args()
a.output.parent.mkdir(parents=True, exist_ok=True)
with a.output.open('xb') as log:
    client = Installer(a.port, log)
    try:
        client.command('CARUSB QOICHECK', 'QOICHECK')
        deadline = time.monotonic() + 240
        expected = a.expected_frames
        while time.monotonic() < deadline:
            line = client.connection.readline()
            if not line:
                continue
            log.write(line); log.flush()
            text = line.decode(errors='replace')
            if any(x in text.lower() for x in ('guru meditation', 'stack overflow', 'watchdog got triggered', 'abort()')):
                raise RuntimeError('Board runtime fault')
            if 'QOICHECK' in text:
                print(text.strip(), flush=True)
            fields = dict(re.findall(r'(\w+)=([^\s]+)', text))
            if 'QOICHECK BEGIN' in text:
                if int(fields['frames']) != expected:
                    raise RuntimeError('Unexpected material frame count')
            if 'QOICHECK END' in text:
                if (not expected or int(fields['frames']) != expected or fields['status'] != 'complete' or
                        any(fields.get(key) != '1' for key in ('equal_rgb565', 'dirty_coverage', 'readonly'))):
                    raise RuntimeError('Verification incomplete or pixels/dirty coverage differ')
                a.output.with_suffix('.json').write_text(json.dumps(fields, indent=2) + '\n')
                break
        else:
            raise TimeoutError('Read-only QOI verification timed out')
    finally:
        client.connection.close()
