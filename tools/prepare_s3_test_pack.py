"""Make a bounded, independently flashable S3 test pack from the active pack."""
import hashlib
import json
import struct
import zlib
from pathlib import Path
import io
from PIL import Image, ImageOps

from build_frame_pack import ENTRY, HEADER, MAGIC, validate_pack
from material_config import load_material


def main():
    root = Path(__file__).resolve().parents[1]
    material = load_material()
    source = (material["output"] / "frames.carpack").read_bytes()
    metadata = validate_pack(source)
    count = metadata["frame_count"]
    indices = list(range(0, count, 4))
    table, payload = bytearray(), bytearray()
    for sequence, index in enumerate(indices):
        offset, size, crc, _ = ENTRY.unpack_from(source, HEADER.size + index * ENTRY.size)
        while len(payload) % 4:
            payload.append(0)
        table.extend(ENTRY.pack(HEADER.size + len(indices) * ENTRY.size + len(payload),
                                size, crc, sequence))
        payload.extend(source[offset:offset + size])
    header = HEADER.pack(MAGIC, 1, len(indices), metadata["width"], metadata["height"],
                         HEADER.size + len(table) + len(payload), zlib.crc32(table),
                         zlib.crc32(payload), 0)
    header = bytearray(header)
    struct.pack_into("<I", header, 36, zlib.crc32(header))
    result = bytes(header + table + payload)
    summary = validate_pack(result)
    if len(result) > 0x180000:
        raise ValueError("Test pack exceeds the dedicated 1.5 MiB test partition")
    summary.update(material_id=material["id"], source_indices=indices,
                   sha256=hashlib.sha256(result).hexdigest(), partition_offset="0x880000",
                   partition_bytes=0x180000, source_sha256=hashlib.sha256(source).hexdigest(),
                   purpose="SD-less temporary test; full material remains on SD roadmap")
    output = root / "artifacts/s3-car-app-2026-10-11"
    output.mkdir(parents=True, exist_ok=True)
    (output / "frames.carpack").write_bytes(result)
    (output / "material.json").write_text(json.dumps(summary, indent=2) + "\n", encoding="utf-8")
    # A single launcher thumbnail is compiled into the UI; the actual frame
    # sequence remains in its separate car_frames partition.
    offset, size, _, _ = ENTRY.unpack_from(result, HEADER.size)
    with Image.open(io.BytesIO(result[offset:offset + size])) as image:
        icon = ImageOps.pad(image.convert("RGB"), (96, 96), color=(12, 18, 26))
    pixels = bytearray()
    for red, green, blue in icon.getdata():
        pixels.extend(struct.pack("<H", ((red >> 3) << 11) | ((green >> 2) << 5) | (blue >> 3)))
    values = [", ".join(f"0x{b:02x}" for b in pixels[i:i + 24]) for i in range(0, len(pixels), 24)]
    cpp = '#include "lvgl.h"\nstatic const uint8_t pixels[] = {\n' + ",\n".join(values) + '\n};\n'
    cpp += ('extern const lv_image_dsc_t car_launcher_icon = {\n'
            ' .header = {.magic = LV_IMAGE_HEADER_MAGIC, .cf = LV_COLOR_FORMAT_RGB565,\n'
            '            .flags = 0, .w = 96, .h = 96, .stride = 192},\n'
            ' .data_size = sizeof(pixels), .data = pixels\n};\n')
    (root / "components/CarDisplay/CarIcon.cpp").write_text(cpp, encoding="utf-8")
    print(json.dumps({k: v for k, v in summary.items() if k != "source_indices"}, indent=2))


if __name__ == "__main__":
    main()
