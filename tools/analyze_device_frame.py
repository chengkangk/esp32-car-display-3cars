"""Compare a CRC-verified device RGB565 export with the exact packed JPEG."""
import io
import json
import struct
import zlib
import sys
from pathlib import Path
import numpy as np
from PIL import Image

root = Path(__file__).resolve().parents[1]
folder = root / ("backups/device-frame-spi" if len(sys.argv) > 1 and sys.argv[1] == "S" else "backups/device-frame")
meta = json.loads((folder / "metadata.json").read_text())
raw = (folder / "pixels.rgb565").read_bytes()
assert len(raw) == meta["size"] and zlib.crc32(raw) == meta["crc"]
pack = (root / "assets/prepared/toyota-supra-sequence/frames.carpack").read_bytes()
offset, size, crc, index = struct.unpack_from("<4I", pack, 64 + (meta["frame"] - 1) * 16)
jpeg = pack[offset:offset+size]
assert zlib.crc32(jpeg) == crc
expected = Image.open(io.BytesIO(jpeg)).convert("RGB")
rgb = np.asarray(expected, dtype=np.uint16)
words = np.frombuffer(raw, dtype="<u2").reshape(meta["height"], meta["width"])

def unpack565(words):
    return np.stack([((words >> 11) & 31) * 255 // 31,
                     ((words >> 5) & 63) * 255 // 63,
                     (words & 31) * 255 // 31], axis=2).astype(np.uint8)

device_rgb = unpack565(words)
swapped_rgb = unpack565(words.byteswap())
dark = rgb.max(axis=2) < 16
unexpected = dark & (device_rgb.max(axis=2) > 128)
coordinates = np.argwhere(unexpected)
result = {
    "frame": meta["frame"], "device_crc_verified": True,
    "mean_absolute_rgb_error": float(np.abs(device_rgb.astype(np.int16) - rgb.astype(np.int16)).mean()),
    "mean_error_if_bytes_swapped": float(np.abs(swapped_rgb.astype(np.int16) - rgb.astype(np.int16)).mean()),
    "dark_reference_pixels": int(dark.sum()), "unexpected_bright_pixels_on_dark_background": int(unexpected.sum()),
    "examples": [{"x": int(x), "y": int(y), "device": device_rgb[y,x].tolist(),
                  "reference": rgb[y,x].tolist()} for y,x in coordinates[:12]],
}
Image.fromarray(device_rgb).save(folder / "device-rendered.png")
expected.save(folder / "expected-pack.png")
(folder / "comparison.json").write_text(json.dumps(result, indent=2) + "\n")
print(json.dumps(result, indent=2))
