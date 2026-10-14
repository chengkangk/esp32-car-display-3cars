"""Run the bounded codec comparison without changing the active material pack."""
import argparse
import json
import re
import time
from pathlib import Path
from install_s3_sd_material import Installer

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('--port', default='COM4')
parser.add_argument('--output', type=Path, required=True)
args = parser.parse_args()
args.output.parent.mkdir(parents=True, exist_ok=True)
with args.output.open('xb') as log:
    client = Installer(args.port, log)
    results = []
    try:
        client.command('CARUSB CODEC', 'CODEC')
        deadline = time.monotonic() + 180
        while time.monotonic() < deadline:
            line = client.connection.readline()
            if not line:
                continue
            log.write(line); log.flush()
            text = line.decode(errors='replace')
            if any(marker in text for marker in ('stack overflow', 'Guru Meditation', 'Rebooting', 'abort()')):
                raise RuntimeError('Device exception or reboot; codec result invalid')
            if 'CODEC' in text:
                print(text.strip(), flush=True)
            if 'CODEC RESULT' in text:
                values = dict(re.findall(r'(\w+)=([^\s]+)', text))
                results.append(values)
            if 'CODEC END' in text:
                if 'status=complete equal_rgb565=1' not in text or len(results) != 4 or any(int(r['samples']) != 48 for r in results):
                    raise RuntimeError('Codec run cancelled or pixels differ')
                args.output.with_suffix('.json').write_text(json.dumps(results, indent=2) + '\n')
                break
        else:
            raise TimeoutError('Codec comparison did not complete')
    finally:
        client.connection.close()
