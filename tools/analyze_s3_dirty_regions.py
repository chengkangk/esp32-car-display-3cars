"""Read-only estimate of exact RGB565 changes in all selected source JPEGs."""
import argparse
import json
from pathlib import Path
import numpy as np
from PIL import Image
from material_config import load_material, ordered_frames

def rgb565(path):
    with Image.open(path) as image:
        rgb = np.asarray(image.convert('RGB'), dtype=np.uint16)
    return ((rgb[..., 0] >> 3) << 11) | ((rgb[..., 1] >> 2) << 5) | (rgb[..., 2] >> 3)

def bounds(mask):
    ys, xs = np.nonzero(mask)
    if not len(xs):
        return None, 0.0
    # The BSP requires even x/y boundaries; include every differing pixel.
    x1, y1 = int(xs.min()) & ~1, int(ys.min()) & ~1
    x2, y2 = (int(xs.max()) + 2) & ~1, (int(ys.max()) + 2) & ~1
    return [x1, y1, x2, y2], (x2-x1)*(y2-y1) / mask.size

def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--output', type=Path, required=True)
    args = parser.parse_args()
    material = load_material()
    files = [path for _, path in ordered_frames(material)]
    frames = [rgb565(path) for path in files]
    union = np.zeros(frames[0].shape, dtype=bool)
    ratios, changed = [], []
    for i, frame in enumerate(frames):
        union |= frame != frames[0]
        mask = frame != frames[(i-1) % len(frames)]
        _, ratio = bounds(mask)
        ratios.append(ratio)
        changed.append(float(mask.mean()))
    box, ratio = bounds(union)
    report = {'frames': len(frames), 'width': frames[0].shape[1], 'height': frames[0].shape[0],
              'decoder': 'Pillow RGB to RGB565, not the device JPEG decoder',
              'all_views_bbox': box, 'all_views_area_ratio': ratio,
              'adjacent_bbox_ratio': {'min': min(ratios), 'median': float(np.median(ratios)),
                                     'p95': float(np.percentile(ratios, 95)), 'max': max(ratios)},
              'adjacent_changed_pixels_ratio_median': float(np.median(changed)),
              'note': 'No material modification. Device-side exact comparison is required for correctness.'}
    args.output.parent.mkdir(parents=True, exist_ok=True)
    with args.output.open('x', encoding='utf-8') as output:
        json.dump(report, output, indent=2)
    print(json.dumps(report, indent=2))

if __name__ == '__main__':
    main()
