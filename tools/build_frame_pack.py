"""Build an independent, checksummed JPEG frame pack for the measured C5 board."""

import argparse
import hashlib
import io
import json
import struct
import zlib
from pathlib import Path

from PIL import Image
from material_config import load_material, ordered_frames

MAGIC = b"CARPK01\0"
HEADER = struct.Struct("<8s8I24x")
ENTRY = struct.Struct("<4I")
BANK_BYTES = 7 * 1024 * 1024
MAX_JPEG_BYTES = 128 * 1024


def validate_pack(data, capacity=BANK_BYTES, max_width=280, max_height=240):
    if len(data) < HEADER.size:
        raise ValueError("Truncated header")
    magic, version, count, width, height, total, table_crc, payload_crc, header_crc = HEADER.unpack_from(data)
    header = bytearray(data[:HEADER.size])
    struct.pack_into("<I", header, 36, 0)
    if magic != MAGIC or version != 1 or zlib.crc32(header) != header_crc:
        raise ValueError("Unsupported or corrupt header")
    if not 1 <= count <= 4096 or not 1 <= width <= max_width or not 1 <= height <= max_height:
        raise ValueError("Invalid frame count or geometry")
    table_end = HEADER.size + count * ENTRY.size
    if total != len(data) or total > capacity or table_end > total:
        raise ValueError("Pack length exceeds capacity or is incomplete")
    if zlib.crc32(data[HEADER.size:table_end]) != table_crc or zlib.crc32(data[table_end:]) != payload_crc:
        raise ValueError("Corrupt table or payload")
    previous_end = table_end
    for index in range(count):
        offset, size, crc, sequence = ENTRY.unpack_from(data, HEADER.size + index * ENTRY.size)
        if sequence != index or offset < previous_end or size > MAX_JPEG_BYTES or size < 4 or offset + size > total:
            raise ValueError("Invalid frame span or order")
        jpeg = data[offset:offset + size]
        if zlib.crc32(jpeg) != crc:
            raise ValueError("Frame checksum mismatch")
        with Image.open(io.BytesIO(jpeg)) as image:
            if image.format != "JPEG" or image.size != (width, height) or image.info.get("progressive"):
                raise ValueError("Unsupported JPEG")
            image.load()
        previous_end = offset + size
    return {"frame_count": count, "width": width, "height": height, "bytes": total}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--config", type=Path, help="Repository-local material config with a new output directory")
    args = parser.parse_args()
    root = Path(__file__).resolve().parents[1]
    material = load_material(args.config)
    output = material["output"]
    if args.config is not None and output.exists():
        parser.error(f"Output directory already exists: {output}")
    frames = ordered_frames(material)
    order = material.get("frame_order", "forward")
    if order == "reverse_keep_first":
        frames = frames[:1] + frames[:0:-1]
    elif order != "forward":
        raise ValueError(f"Unsupported frame order: {order}")
    payload = bytearray()
    table = bytearray()
    sizes = []
    width, height = material.get("target_width", 280), material.get("target_height", 240)
    capacity = material.get("pack_capacity_bytes", BANK_BYTES)
    for index, (_, file) in enumerate(frames):
        if material.get("preserve_jpeg", False):
            data = file.read_bytes()
            with Image.open(io.BytesIO(data)) as image:
                if image.format != "JPEG" or image.size != (width, height) or image.info.get("progressive"):
                    raise ValueError("Unsupported source JPEG or mixed dimensions")
                image.load()
        else:
            with Image.open(file) as original:
                image = original.convert("RGB")
                image.thumbnail((width, height), Image.Resampling.LANCZOS)
            if image.size != (width, height):
                raise ValueError("Mixed frame dimensions")
            jpeg = io.BytesIO()
            image.save(jpeg, format="JPEG", quality=92, subsampling=2, progressive=False, optimize=True)
            data = jpeg.getvalue()
        if len(data) > MAX_JPEG_BYTES:
            raise ValueError("Frame exceeds decoder input budget")
        while len(payload) % 4:
            payload.append(0)
        offset = HEADER.size + len(frames) * ENTRY.size + len(payload)
        table.extend(ENTRY.pack(offset, len(data), zlib.crc32(data), index))
        payload.extend(data)
        sizes.append(len(data))
    total = HEADER.size + len(table) + len(payload)
    header = HEADER.pack(MAGIC, 1, len(frames), width, height, total, zlib.crc32(table), zlib.crc32(payload), 0)
    crc = zlib.crc32(header)
    header = HEADER.pack(MAGIC, 1, len(frames), width, height, total, zlib.crc32(table), zlib.crc32(payload), crc)
    pack = header + table + payload
    result = validate_pack(pack, capacity, width, height)
    output.mkdir(parents=True, exist_ok=args.config is None)
    (output / "frames.carpack").write_bytes(pack)
    result.update({"material_id": material["id"],
                   "frame_order": order,
                   "source_indices": [number for number, _ in frames],
                   "source": material["source"].relative_to(root).as_posix(),
                   "version": 1, "bank_capacity_bytes": capacity,
                   "preserve_jpeg": material.get("preserve_jpeg", False),
                   "quality": None if material.get("preserve_jpeg", False) else 92,
                   "max_frame_bytes": max(sizes), "min_frame_bytes": min(sizes),
                   "sha256": hashlib.sha256(pack).hexdigest(), "header_crc32": f"{crc:08x}"})
    (output / "manifest.json").write_text(json.dumps(result, indent=2) + "\n", encoding="utf-8")
    print(json.dumps(result, indent=2))


if __name__ == "__main__":
    main()
