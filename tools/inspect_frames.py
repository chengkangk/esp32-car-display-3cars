"""Measure the selected source frames without changing the originals."""

import hashlib
import json
from collections import Counter
from pathlib import Path

from PIL import Image
from material_config import load_material, ordered_frames


def main():
    root = Path(__file__).resolve().parents[1]
    material = load_material()
    source = material["source"]
    files = ordered_frames(material)
    records = []
    for index, file in files:
        with Image.open(file) as image:
            width, height = image.size
            mode, format_name = image.mode, image.format
            image.verify()
        records.append({
            "index": index, "filename": file.name,
            "bytes": file.stat().st_size, "width": width, "height": height,
            "mode": mode, "format": format_name,
        })
    records.sort(key=lambda record: record["index"])
    indices = [record["index"] for record in records]
    if len(indices) != len(set(indices)):
        raise SystemExit("Duplicate frame indices")
    report = {
        "source": str(source.relative_to(root)).replace("\\", "/"),
        "material_id": material["id"],
        "archive": material["archive"].relative_to(root).as_posix(),
        "archive_bytes": material["archive"].stat().st_size if material["archive"].exists() else None,
        "archive_sha256": hashlib.sha256(material["archive"].read_bytes()).hexdigest() if material["archive"].exists() else None,
        "frame_count": len(records), "total_frame_bytes": sum(record["bytes"] for record in records),
        "min_index": min(indices), "max_index": max(indices),
        "missing_indices": sorted(set(range(min(indices), max(indices) + 1)) - set(indices)),
        "dimensions": dict(Counter(f'{record["width"]}x{record["height"]}' for record in records)),
        "formats": dict(Counter(record["format"] for record in records)),
        "modes": dict(Counter(record["mode"] for record in records)),
        "frames": records,
    }
    output = source / "inspection.json"
    output.write_text(json.dumps(report, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")
    print(json.dumps({key: value for key, value in report.items() if key != "frames"}, indent=2))


if __name__ == "__main__":
    main()
