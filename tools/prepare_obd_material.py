"""Prepare independent JPEG material for the 466x466 OBD prototype.

Inputs are extracted copies in this repository. Preserve every input frame;
fit onto black canvases without stretching. Output is a new-board-only pack.
"""
import argparse
import hashlib
import io
import json
import re
import struct
from pathlib import Path

from PIL import Image, ImageOps

MAGIC = b"OBDMAT01"
HEADER = struct.Struct("<8sIIII")
ENTRY = struct.Struct("<IIII")


def natural(path):
    return [int(s) if s.isdigit() else s.lower() for s in re.split(r"(\d+)", path.name)]


def prepare(car_dir, dash_dir, destination):
    car = sorted(car_dir.rglob("*.jpg"), key=natural)
    dash = sorted(dash_dir.rglob("*.jpg"), key=natural)
    if not car or not dash:
        raise ValueError("Both car and dashboard source frames are required")
    car = car[:1] + car[:0:-1] # Preserve the base product's reverse_keep_first order.
    offset = HEADER.size + ENTRY.size * (len(car) + len(dash))
    entries, payloads, records = [], [], []
    for files, dimensions, role in [(car, (360, 250), "car"), (dash, (248, 112), "dashboard")]:
        for source in files:
            with Image.open(source) as original:
                rgb = ImageOps.exif_transpose(original).convert("RGB")
                source_size = rgb.size
                fitted = ImageOps.contain(rgb, dimensions, Image.Resampling.LANCZOS)
                canvas = Image.new("RGB", dimensions, "black")
                canvas.paste(fitted, ((dimensions[0] - fitted.width) // 2,
                                     (dimensions[1] - fitted.height) // 2))
                encoded = io.BytesIO()
                canvas.save(encoded, "JPEG", quality=75, subsampling=2, optimize=True,
                            progressive=False)
            data = encoded.getvalue()
            entries.append(ENTRY.pack(offset, len(data), *dimensions))
            payloads.append(data)
            records.append({"role": role, "source": str(source), "source_size": source_size,
                            "source_sha256": hashlib.sha256(source.read_bytes()).hexdigest(),
                            "offset": offset, "size": len(data), "dimensions": dimensions})
            offset += len(data)
    result = HEADER.pack(MAGIC, 1, len(car), len(dash), offset) + b"".join(entries + payloads)
    if destination.exists():
        raise FileExistsError(destination)
    destination.parent.mkdir(parents=True, exist_ok=True)
    destination.write_bytes(result)
    manifest = {"format": MAGIC.decode(), "version": 1, "car_frames": len(car),
                "car_order": "reverse_keep_first",
                "dashboard_frames": len(dash), "bytes": len(result),
                "sha256": hashlib.sha256(result).hexdigest(), "frames": records}
    destination.with_suffix(".json").write_text(json.dumps(manifest, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")
    print(json.dumps({k: v for k, v in manifest.items() if k != "frames"}, indent=2))


if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("--car", type=Path, required=True)
    p.add_argument("--dashboard", type=Path, required=True)
    p.add_argument("--output", type=Path, required=True)
    a = p.parse_args()
    prepare(a.car, a.dashboard, a.output)
