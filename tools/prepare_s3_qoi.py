"""Build and verify an optional QOI companion on-device; retain original JPEG."""
raise SystemExit("On-device QOI generation is disabled pending review for the current 1.8 V2 deployment. See README.md.")
import argparse
import time
from pathlib import Path
from install_s3_sd_material import Installer

parser=argparse.ArgumentParser(description=__doc__)
parser.add_argument('--port',default='COM4')
parser.add_argument('--output',type=Path,required=True)
args=parser.parse_args()
args.output.parent.mkdir(parents=True,exist_ok=True)
with args.output.open('xb') as log:
    client=Installer(args.port,log)
    try:
        client.command('CARUSB QOIPREP','QOIPREP')
        deadline=time.monotonic()+900
        while time.monotonic()<deadline:
            line=client.connection.readline()
            if not line:continue
            log.write(line);log.flush()
            text=line.decode(errors='replace')
            if any(marker in text for marker in ('stack overflow','Guru Meditation','Rebooting','abort()')):
                raise RuntimeError('Device fault; QOI conversion invalid')
            if 'QOIPREP' in text:print(text.strip(),flush=True)
            if 'QOIPREP END' in text:
                if 'status=complete' not in text or 'all_rgb565_equal=1 readback_verified=1' not in text:
                    raise RuntimeError('QOI conversion cancelled or verification failed')
                break
        else:raise TimeoutError('QOI conversion incomplete')
    finally:client.connection.close()
