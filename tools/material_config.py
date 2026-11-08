"""Resolve the selected local material without changing historical test assets."""
import json
import re
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]


def load_material(config_path=None):
    config_path = (ROOT / (config_path or "assets/active-material.json")).resolve()
    if not config_path.is_relative_to(ROOT):
        raise ValueError("Material config must stay within the project")
    config = json.loads(config_path.read_text(encoding="utf-8"))
    for key in ("source", "output", "archive"):
        path = (ROOT / config[key]).resolve()
        if not path.is_relative_to(ROOT):
            raise ValueError(f"Material {key} must stay within the project")
        config[key] = path
    config["pattern"] = re.compile(config["filename_pattern"])
    return config


def ordered_frames(config):
    frames = []
    for file in config["source"].glob("*.jpg"):
        match = config["pattern"].fullmatch(file.name)
        if match is None:
            raise ValueError(f"Unexpected frame name: {file.name}")
        frames.append((int(match.group(1)), file))
    frames.sort()
    if not frames or [number for number, _ in frames] != list(range(1, len(frames) + 1)):
        raise ValueError("Missing or duplicate sequence indices")
    return frames
