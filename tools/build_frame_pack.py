"""Build an independent, checksummed JPEG frame pack for the measured C5 board."""

import hashlib
import io
import json
import re
import struct
import zlib
from pathlib import Path

from PIL import Image

MAGIC = b"CARPK01\0"
HEADER = struct.Struct("<8s8I24x")
ENTRY = struct.Struct("<4I")
BANK_BYTES = 7 * 1024 * 1024
MAX_JPEG_BYTES = 64 * 1024


def validate_pack(data):
    if len(data) < HEADER.size:
        raise ValueError("Truncated header")
    magic, version, count, width, height, total, table_crc, payload_crc, header_crc = HEADER.unpack_from(data)
    header = bytearray(data[:HEADER.size])
    struct.pack_into("<I", header, 36, 0)
    if magic != MAGIC or version != 1 or zlib.crc32(header) != header_crc:
        raise ValueError("Unsupported or corrupt header")
    if not 1 <= count <= 4096 or not 1 <= width <= 280 or not 1 <= height <= 240:
        raise ValueError("Invalid frame count or geometry")
    table_end = HEADER.size + count * ENTRY.size
    if total != len(data) or total > BANK_BYTES or table_end > total:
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
    root = Path(__file__).resolve().parents[1]
    source = root / "assets/source/toyota-supra/frames"
    frames = []
    for file in source.glob("*.jpg"):
        match = re.fullmatch(r"start\.bip\.2\.(\d+)\.jpg", file.name)
        if not match:
            raise ValueError(f"Unexpected frame name: {file.name}")
        frames.append((int(match.group(1)), file))
    frames.sort()
    if not frames or [number for number, _ in frames] != list(range(1, len(frames) + 1)):
        raise ValueError("Missing or duplicate sequence indices")
    payload = bytearray()
    table = bytearray()
    sizes = []
    width, height = 280, 240
    for index, (_, file) in enumerate(frames):
        with Image.open(file) as original:
            image = original.convert("RGB")
            image.thumbnail((280, 240), Image.Resampling.LANCZOS)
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
    result = validate_pack(pack)
    output = root / "assets/prepared/toyota-supra-sequence"
    output.mkdir(parents=True, exist_ok=True)
    (output / "frames.carpack").write_bytes(pack)
    result.update({"version": 1, "bank_capacity_bytes": BANK_BYTES, "quality": 92,
                   "subsampling": "4:2:0", "max_frame_bytes": max(sizes), "min_frame_bytes": min(sizes),
                   "sha256": hashlib.sha256(pack).hexdigest(), "header_crc32": f"{crc:08x}"})
    (output / "manifest.json").write_text(json.dumps(result, indent=2) + "\n", encoding="utf-8")
    print(json.dumps(result, indent=2))


if __name__ == "__main__":
    main()
