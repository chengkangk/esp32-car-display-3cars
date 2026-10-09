"""Prepare one diagnostic RGB565 frame; never embed the entire source sequence."""

import hashlib
import json
import struct
from pathlib import Path

import PIL
from PIL import Image


def main():
    root = Path(__file__).resolve().parents[1]
    source = root / "assets/source/toyota-supra/frames/start.bip.2.1.jpg"
    output = root / "vendor/ESP32-C5-Touch-LCD-1.69-main/example/esp-idf/main/examples/09_Car_Image/assets"
    output.mkdir(parents=True, exist_ok=True)
    with Image.open(source) as original:
        source_size = original.size
        image = original.convert("RGB")
        image.thumbnail((240, 280), Image.Resampling.LANCZOS)
    width, height = image.size
    payload = bytearray()
    for red, green, blue in image.get_flattened_data():
        rgb565 = ((red >> 3) << 11) | ((green >> 2) << 5) | (blue >> 3)
        payload.extend(struct.pack("<H", rgb565))
    assert len(payload) == width * height * 2
    binary = output / "toyota_supra_frame001.rgb565"
    binary.write_bytes(payload)
    (output / "frame_dimensions.h").write_text(
        f"#pragma once\n#define CAR_IMAGE_WIDTH {width}\n#define CAR_IMAGE_HEIGHT {height}\n",
        encoding="ascii",
    )
    report_dir = root / "assets/prepared/toyota-supra-single"
    report_dir.mkdir(parents=True, exist_ok=True)
    image.save(report_dir / "preview.png")
    metadata = {
        "purpose": "Single-frame hardware diagnostic; not the final material package format",
        "source": str(source.relative_to(root)).replace("\\", "/"),
        "source_sha256": hashlib.sha256(source.read_bytes()).hexdigest(),
        "source_size": source_size, "display_size": [240, 280],
        "prepared_size": [width, height], "bytes": len(payload),
        "encoding": "RGB565 little-endian, row-major, no padding",
        "sha256": hashlib.sha256(payload).hexdigest(), "pillow_version": PIL.__version__,
    }
    (report_dir / "manifest.json").write_text(
        json.dumps(metadata, indent=2) + "\n", encoding="utf-8"
    )
    print(json.dumps(metadata, indent=2))


if __name__ == "__main__":
    main()
