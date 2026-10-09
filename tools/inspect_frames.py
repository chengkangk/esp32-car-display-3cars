"""Measure Toyota Supra source frames without changing the originals."""

import hashlib
import json
import re
from collections import Counter
from pathlib import Path

from PIL import Image


def main():
    root = Path(__file__).resolve().parents[1]
    source = root / "assets/source/toyota-supra/frames"
    files = list(source.glob("*.jpg"))
    if not files:
        raise SystemExit("No source frames found")
    records = []
    for file in files:
        match = re.fullmatch(r"start\.bip\.2\.(\d+)\.jpg", file.name)
        if match is None:
            raise SystemExit(f"Unrecognized frame name: {file.name}")
        with Image.open(file) as image:
            width, height = image.size
            mode, format_name = image.mode, image.format
            image.verify()
        records.append({
            "index": int(match.group(1)), "filename": file.name,
            "bytes": file.stat().st_size, "width": width, "height": height,
            "mode": mode, "format": format_name,
        })
    records.sort(key=lambda record: record["index"])
    indices = [record["index"] for record in records]
    if len(indices) != len(set(indices)):
        raise SystemExit("Duplicate frame indices")
    report = {
        "source": str(source.relative_to(root)).replace("\\", "/"),
        "archive_bytes": (root / "Toyota-supra.rar").stat().st_size,
        "archive_sha256": hashlib.sha256((root / "Toyota-supra.rar").read_bytes()).hexdigest(),
        "frame_count": len(records), "total_frame_bytes": sum(record["bytes"] for record in records),
        "min_index": min(indices), "max_index": max(indices),
        "missing_indices": sorted(set(range(min(indices), max(indices) + 1)) - set(indices)),
        "dimensions": dict(Counter(f'{record["width"]}x{record["height"]}' for record in records)),
        "formats": dict(Counter(record["format"] for record in records)),
        "modes": dict(Counter(record["mode"] for record in records)),
        "frames": records,
    }
    output = root / "assets/source/toyota-supra/inspection.json"
    output.write_text(json.dumps(report, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")
    print(json.dumps({key: value for key, value in report.items() if key != "frames"}, indent=2))


if __name__ == "__main__":
    main()
