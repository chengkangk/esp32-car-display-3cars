"""Generate an LVGL font directly from the supplied transparent number PNGs."""

from __future__ import annotations

import struct
import zlib
from pathlib import Path


ROOT = Path(__file__).resolve().parents[1]
SOURCE_DIR = ROOT / "tools/s3_clock/numbers"
OUTPUT = ROOT / "tools/s3_clock/ClockDigitsFont.c"
MINUTE_SCALE = 0.8


def paeth(left: int, above: int, upper_left: int) -> int:
    estimate = left + above - upper_left
    left_distance = abs(estimate - left)
    above_distance = abs(estimate - above)
    upper_left_distance = abs(estimate - upper_left)
    if left_distance <= above_distance and left_distance <= upper_left_distance:
        return left
    if above_distance <= upper_left_distance:
        return above
    return upper_left


def read_rgba_png(path: Path) -> tuple[int, int, bytes]:
    data = path.read_bytes()
    if data[:8] != b"\x89PNG\r\n\x1a\n":
        raise ValueError(f"Not a PNG file: {path}")

    offset = 8
    width = height = bit_depth = color_type = interlace = None
    compressed = bytearray()
    while offset < len(data):
        if offset + 12 > len(data):
            raise ValueError(f"Truncated PNG chunk in {path}")
        length = struct.unpack_from(">I", data, offset)[0]
        chunk_type = data[offset + 4 : offset + 8]
        chunk_start = offset + 8
        chunk_end = chunk_start + length
        if chunk_end + 4 > len(data):
            raise ValueError(f"Truncated PNG payload in {path}")
        chunk = data[chunk_start:chunk_end]

        if chunk_type == b"IHDR":
            if length != 13:
                raise ValueError(f"Invalid PNG header in {path}")
            width, height, bit_depth, color_type, compression, filtering, interlace = struct.unpack(
                ">IIBBBBB", chunk
            )
            if bit_depth != 8 or color_type != 6 or compression != 0 or filtering != 0 or interlace != 0:
                raise ValueError(f"Expected non-interlaced 8-bit RGBA PNG: {path}")
        elif chunk_type == b"IDAT":
            compressed.extend(chunk)
        elif chunk_type == b"IEND":
            break
        offset = chunk_end + 4

    if width is None or height is None:
        raise ValueError(f"Missing PNG header in {path}")
    row_bytes = width * 4
    raw = zlib.decompress(compressed)
    expected = height * (row_bytes + 1)
    if len(raw) != expected:
        raise ValueError(f"Unexpected decoded PNG size in {path}: {len(raw)} != {expected}")

    decoded = bytearray(height * row_bytes)
    source_offset = 0
    for y in range(height):
        filter_type = raw[source_offset]
        source_offset += 1
        row_start = y * row_bytes
        for x in range(row_bytes):
            value = raw[source_offset + x]
            left = decoded[row_start + x - 4] if x >= 4 else 0
            above = decoded[row_start - row_bytes + x] if y > 0 else 0
            upper_left = decoded[row_start - row_bytes + x - 4] if y > 0 and x >= 4 else 0

            if filter_type == 1:
                value += left
            elif filter_type == 2:
                value += above
            elif filter_type == 3:
                value += (left + above) // 2
            elif filter_type == 4:
                value += paeth(left, above, upper_left)
            elif filter_type != 0:
                raise ValueError(f"Unsupported PNG filter {filter_type} in {path}")
            decoded[row_start + x] = value & 0xFF
        source_offset += row_bytes

    alpha = bytes(decoded[index] for index in range(3, len(decoded), 4))
    if not any(alpha):
        raise ValueError(f"Empty digit image: {path}")
    return width, height, alpha


def format_array(name: str, values: bytes, per_line: int = 16) -> str:
    lines = []
    for start in range(0, len(values), per_line):
        lines.append("    " + ", ".join(f"0x{value:02x}" for value in values[start : start + per_line]) + ",")
    return f"static LV_ATTRIBUTE_LARGE_CONST const uint8_t {name}[] = {{\n" + "\n".join(lines) + "\n};"


def resize_alpha_area(width: int, height: int, alpha: bytes,
                      target_width: int, target_height: int) -> bytes:
    """Scale an alpha mask with area averaging to retain smooth glyph edges."""
    result = bytearray(target_width * target_height)
    for target_y in range(target_height):
        source_y0 = target_y * height / target_height
        source_y1 = (target_y + 1) * height / target_height
        first_y = int(source_y0)
        last_y = min(height - 1, int(source_y1 - 1e-9))
        for target_x in range(target_width):
            source_x0 = target_x * width / target_width
            source_x1 = (target_x + 1) * width / target_width
            first_x = int(source_x0)
            last_x = min(width - 1, int(source_x1 - 1e-9))
            total = 0.0
            weight_sum = 0.0
            for source_y in range(first_y, last_y + 1):
                y_weight = min(source_y1, source_y + 1) - max(source_y0, source_y)
                for source_x in range(first_x, last_x + 1):
                    x_weight = min(source_x1, source_x + 1) - max(source_x0, source_x)
                    weight = x_weight * y_weight
                    total += alpha[source_y * width + source_x] * weight
                    weight_sum += weight
            result[target_y * target_width + target_x] = int(total / weight_sum + 0.5)
    return bytes(result)


def make_font_data(prefix: str, scale: float, gap: int) -> tuple[bytes, list[str], list[str], int]:
    bitmap = bytearray()
    descriptors = ["    {.bitmap_index = 0, .adv_w = 0, .box_w = 0, .box_h = 0, .ofs_x = 0, .ofs_y = 0},"]
    glyph_sizes = []
    source_line_height = 0

    for digit in range(10):
        width, height, alpha = read_rgba_png(SOURCE_DIR / f"{digit}.png")
        source_line_height = max(source_line_height, height)
        target_width = max(1, int(width * scale + 0.5))
        target_height = max(1, int(height * scale + 0.5))
        glyph_alpha = (alpha if scale == 1.0 and target_width == width and target_height == height
                       else resize_alpha_area(width, height, alpha, target_width, target_height))
        bitmap_index = len(bitmap)
        bitmap.extend(glyph_alpha)
        # Scale both the supplied glyph and its inter-digit gap proportionally.
        advance = int((width + gap) * scale * 16 + 0.5)
        descriptors.append(
            f"    {{.bitmap_index = {bitmap_index}, .adv_w = {advance}, .box_w = {target_width}, "
            f".box_h = {target_height}, .ofs_x = 0, .ofs_y = 0}},"
        )
        glyph_sizes.append(f"{digit}:{target_width}x{target_height}")
    return bytes(bitmap), descriptors, glyph_sizes, max(1, int(source_line_height * scale + 0.5))


def main() -> None:
    hour_bitmap, hour_descriptors, hour_sizes, hour_line_height = make_font_data("clock_digits", 1.0, 4)
    minute_bitmap, minute_descriptors, minute_sizes, minute_line_height = make_font_data(
        "clock_minutes", MINUTE_SCALE, 4
    )

    generated = "\n".join(
        [
            "/* Generated from the supplied tools/s3_clock/numbers/0.png through 9.png. */",
            '#include "lvgl.h"',
            "",
            format_array("clock_digits_bitmap", hour_bitmap),
            "",
            "static const lv_font_fmt_txt_glyph_dsc_t clock_digits_glyph_dsc[] = {",
            *hour_descriptors,
            "};",
            "",
            format_array("clock_minutes_bitmap", minute_bitmap),
            "",
            "static const lv_font_fmt_txt_glyph_dsc_t clock_minutes_glyph_dsc[] = {",
            *minute_descriptors,
            "};",
            "",
            "static const lv_font_fmt_txt_cmap_t clock_digits_cmaps[] = {",
            "    {",
            "        .range_start = 48, .range_length = 10, .glyph_id_start = 1,",
            "        .unicode_list = NULL, .glyph_id_ofs_list = NULL, .list_length = 0,",
            "        .type = LV_FONT_FMT_TXT_CMAP_FORMAT0_TINY",
            "    }",
            "};",
            "",
            "#if LVGL_VERSION_MAJOR >= 8",
            "static const lv_font_fmt_txt_dsc_t clock_digits_dsc = {",
            "#else",
            "static lv_font_fmt_txt_dsc_t clock_digits_dsc = {",
            "#endif",
            "    .glyph_bitmap = clock_digits_bitmap,",
            "    .glyph_dsc = clock_digits_glyph_dsc,",
            "    .cmaps = clock_digits_cmaps,",
            "    .kern_dsc = NULL,",
            "    .kern_scale = 0,",
            "    .cmap_num = 1,",
            "    .bpp = 8,",
            "    .kern_classes = 0,",
            "    .bitmap_format = LV_FONT_FMT_TXT_PLAIN,",
            "};",
            "",
            "const lv_font_t clock_digits_font = {",
            "    .get_glyph_dsc = lv_font_get_glyph_dsc_fmt_txt,",
            "    .get_glyph_bitmap = lv_font_get_bitmap_fmt_txt,",
            "    .line_height = 48,",
            "    .base_line = 0,",
            "#if LV_VERSION_CHECK(7, 4, 0) || LVGL_VERSION_MAJOR >= 8",
            "    .underline_position = -3,",
            "    .underline_thickness = 2,",
            "#endif",
            "    .dsc = &clock_digits_dsc,",
            "};",
            "",
            "#if LVGL_VERSION_MAJOR >= 8",
            "static const lv_font_fmt_txt_dsc_t clock_minutes_dsc = {",
            "#else",
            "static lv_font_fmt_txt_dsc_t clock_minutes_dsc = {",
            "#endif",
            "    .glyph_bitmap = clock_minutes_bitmap,",
            "    .glyph_dsc = clock_minutes_glyph_dsc,",
            "    .cmaps = clock_digits_cmaps,",
            "    .kern_dsc = NULL,",
            "    .kern_scale = 0,",
            "    .cmap_num = 1,",
            "    .bpp = 8,",
            "    .kern_classes = 0,",
            "    .bitmap_format = LV_FONT_FMT_TXT_PLAIN,",
            "};",
            "",
            "const lv_font_t clock_minutes_font = {",
            "    .get_glyph_dsc = lv_font_get_glyph_dsc_fmt_txt,",
            "    .get_glyph_bitmap = lv_font_get_bitmap_fmt_txt,",
            f"    .line_height = {minute_line_height},",
            "    .base_line = 0,",
            "#if LV_VERSION_CHECK(7, 4, 0) || LVGL_VERSION_MAJOR >= 8",
            "    .underline_position = -3,",
            "    .underline_thickness = 2,",
            "#endif",
            "    .dsc = &clock_minutes_dsc,",
            "};",
            "",
        ]
    )
    OUTPUT.write_text(generated, encoding="utf-8")
    print(
        f"Generated {OUTPUT.relative_to(ROOT)} from supplied number PNGs; "
        f"hours native ({', '.join(hour_sizes)}), minutes {MINUTE_SCALE:.0%} "
        f"({', '.join(minute_sizes)}), line height {minute_line_height}px"
    )


if __name__ == "__main__":
    main()
