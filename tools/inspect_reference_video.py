"""Extract local reference-video frames for visual inspection."""

import subprocess
import sys
from pathlib import Path

from PIL import Image, ImageDraw

root = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(root / "tools/video-runtime"))
import imageio_ffmpeg

source = Path(sys.argv[1])
output = root / "docs/reference-video-frames"
output.mkdir(parents=True, exist_ok=True)
result = subprocess.run([
    imageio_ffmpeg.get_ffmpeg_exe(), "-hide_banner", "-y", "-i", str(source),
    "-vf", "fps=1,scale=-1:360", "-frames:v", "24", str(output / "frame-%02d.png")
], capture_output=True, text=True, errors="replace", check=True)
print(result.stderr[-2200:])
frames = sorted(output.glob("frame-*.png"))
tiles = []
for index, file in enumerate(frames):
    with Image.open(file) as image:
        tile = Image.new("RGB", (image.width, image.height + 24), "#202020")
        tile.paste(image, (0, 24))
        ImageDraw.Draw(tile).text((8, 5), f"{index}s", fill="white")
        tiles.append(tile)
columns = min(6, len(tiles))
sheet = Image.new("RGB", (columns * tiles[0].width, ((len(tiles) + columns - 1) // columns) * tiles[0].height), "#202020")
for index, tile in enumerate(tiles):
    sheet.paste(tile, ((index % columns) * tile.width, (index // columns) * tile.height))
sheet.save(output / "contact-sheet.jpg")
print(f"Extracted {len(frames)} frames; contact-sheet={output / 'contact-sheet.jpg'}")
