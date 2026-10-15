"""Generate all three S3 launcher icons from the supplied icon artwork."""
import hashlib
import json
import struct
from pathlib import Path

from PIL import Image, ImageOps


ICONS = (
    ("car_launcher_icon", "car-display.png"),
    ("clock_launcher_icon", "clock.png"),
    ("settings_launcher_icon", "settings.png"),
)
SIZE = (96, 96)
BACKGROUND = (12, 18, 26)


def convert_icon(source: Path):
    with Image.open(source) as original:
        rgba = original.convert("RGBA")
        background = Image.new("RGBA", rgba.size, (*BACKGROUND, 255))
        background.alpha_composite(rgba)
        icon = ImageOps.pad(background.convert("RGB"), SIZE,
                            method=Image.Resampling.LANCZOS,
                            color=BACKGROUND)

    pixels = bytearray()
    preview = bytearray()
    for red, green, blue in icon.get_flattened_data():
        value = ((red >> 3) << 11) | ((green >> 2) << 5) | (blue >> 3)
        pixels.extend(struct.pack("<H", value))
        preview.extend(((value >> 11) * 255 // 31,
                        ((value >> 5) & 63) * 255 // 63,
                        (value & 31) * 255 // 31))
    return bytes(pixels), bytes(preview)


def main():
    root = Path(__file__).resolve().parents[1]
    source_dir = root / "assets/source/app-icons"
    output_dir = root / "assets/prepared/app-icons"
    output_dir.mkdir(parents=True, exist_ok=True)

    arrays = []
    metadata = []
    for symbol, filename in ICONS:
        source = source_dir / filename
        if not source.is_file():
            raise FileNotFoundError(f"Required launcher icon is missing: {source}")
        pixels, preview = convert_icon(source)
        assert len(pixels) == SIZE[0] * SIZE[1] * 2
        array_name = symbol.removesuffix("_icon") + "_pixels"
        values = [", ".join(f"0x{byte:02x}" for byte in pixels[index:index + 24])
                  for index in range(0, len(pixels), 24)]
        arrays.append(
            f"static const uint8_t {array_name}[] = {{\n" +
            ",\n".join(values) + "\n};\n" +
            f"extern const lv_image_dsc_t {symbol} = {{\n" +
            " .header = {.magic = LV_IMAGE_HEADER_MAGIC, .cf = LV_COLOR_FORMAT_RGB565,\n" +
            f"            .flags = 0, .w = {SIZE[0]}, .h = {SIZE[1]}, .stride = {SIZE[0] * 2}}},\n" +
            f" .data_size = sizeof({array_name}), .data = {array_name}\n" +
            "};\n"
        )
        Image.frombytes("RGB", SIZE, preview).save(output_dir / filename)
        metadata.append({
            "symbol": symbol,
            "source": source.relative_to(root).as_posix(),
            "source_sha256": hashlib.sha256(source.read_bytes()).hexdigest(),
            "width": SIZE[0],
            "height": SIZE[1],
            "bytes": len(pixels),
            "encoding": "RGB565 little-endian",
            "background_rgb": list(BACKGROUND),
            "resize": "aspect-preserving pad",
            "pixel_sha256": hashlib.sha256(pixels).hexdigest(),
        })

    cpp = (
        "// Generated from assets/source/app-icons by tools/prepare_s3_icon.py\n"
        '#include "lvgl.h"\n' + "\n".join(arrays)
    )
    (root / "components/CarDisplay/CarIcon.cpp").write_text(
        cpp, encoding="utf-8", newline="\n"
    )
    (output_dir / "launcher-icons.json").write_text(
        json.dumps(metadata, indent=2) + "\n", encoding="utf-8"
    )
    print(json.dumps(metadata, indent=2))


if __name__ == "__main__":
    main()
