"""Convert the supplied Clock JPG sequence to embedded RGB565 frames."""

from pathlib import Path
import struct

from PIL import Image


ROOT = Path(__file__).resolve().parents[1]
SOURCE_DIR = ROOT / "tools/s3_clock/imported"
OUTPUT_DIR = ROOT / "tools/s3_clock"
WIDTH = 312
HEIGHT = 128
FRAME_COUNT = 16


def convert_frame(source: Path, destination: Path) -> None:
    with Image.open(source) as image:
        if image.format != "JPEG":
            raise ValueError(f"Expected a JPEG frame: {source}")
        image = image.convert("RGB").resize((WIDTH, HEIGHT), Image.Resampling.LANCZOS)
        rgb = image.tobytes()

    output = bytearray(WIDTH * HEIGHT * 2)
    for pixel in range(WIDTH * HEIGHT):
        source_offset = pixel * 3
        red, green, blue = rgb[source_offset : source_offset + 3]
        value = ((red >> 3) << 11) | ((green >> 2) << 5) | (blue >> 3)
        struct.pack_into("<H", output, pixel * 2, value)

    if len(output) != WIDTH * HEIGHT * 2:
        raise RuntimeError(f"Unexpected frame size: {source}")
    destination.write_bytes(output)


def main() -> None:
    sources = sorted(SOURCE_DIR.rglob("*.jpg"), key=lambda path: path.name)
    if len(sources) != FRAME_COUNT:
        raise SystemExit(
            f"Expected {FRAME_COUNT} JPG frames under {SOURCE_DIR}, found {len(sources)}"
        )

    total_bytes = 0
    for index, source in enumerate(sources):
        destination = OUTPUT_DIR / f"clock_frame_{index:02d}.rgb565"
        convert_frame(source, destination)
        total_bytes += destination.stat().st_size

    print(
        f"Generated {FRAME_COUNT} RGB565 frames at {WIDTH}x{HEIGHT} "
        f"({total_bytes} bytes total)"
    )


if __name__ == "__main__":
    main()
