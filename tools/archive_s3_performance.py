"""Archive a performance candidate without touching existing snapshots."""
import argparse
import hashlib
import json
import shutil
import zipfile
from pathlib import Path

p = argparse.ArgumentParser(description=__doc__)
p.add_argument('directory', type=Path)
a = p.parse_args()
root = Path(__file__).resolve().parents[1]
directory = a.directory.resolve()
directory.mkdir(parents=True, exist_ok=True)
shutil.copy2(root / 'build-s3-app/s3_car_app.bin', directory / 's3_car_app.bin')
paths = [root / 'AGENTS.md', root / 'tools/s3_performance_profile.json',
         root / 'tools/verify_s3_qoi.py', root / 'tools/archive_s3_performance.py',
         root / 'firmware/s3-car-app/main/car_sd_install.cpp',
         root / 'firmware/s3-car-app/main/main.cpp', root / 'firmware/s3-car-app/sdkconfig',
         root / 'build-s3-app/config/sdkconfig.h']
for pattern in ('components/CarDisplay/*.*', 'tools/*s3*performance*.py',
                'tools/*benchmark*.py', 'tools/test_s3_*.cpp', 'docs/s3-*performance*.md',
                'docs/s3-stream-pipeline.md', 'docs/s3-motion-fps.md'):
    paths.extend(root.glob(pattern))
paths = sorted(set(path for path in paths if path.is_file()))
manifest = {path.relative_to(root).as_posix(): hashlib.sha256(path.read_bytes()).hexdigest()
            for path in paths}
(directory / 'source-sha256.json').write_text(json.dumps(manifest, indent=2) + '\n', encoding='utf-8')
with zipfile.ZipFile(directory / 'source-snapshot.zip', 'x', zipfile.ZIP_DEFLATED) as output:
    for path in paths:
        output.write(path, path.relative_to(root).as_posix())
print('Snapshot:', directory)
print('Firmware SHA256:', hashlib.sha256((directory / 's3_car_app.bin').read_bytes()).hexdigest())
