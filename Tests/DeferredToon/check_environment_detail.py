"""Check -ToonEnvironmentTest captures. Requires NumPy and OpenCV.

Run with the output directory printed by verify_row_lod_editor.py. Every pair
leaves analytic rows enabled. Values are adjacent-frame mean absolute RGB
differences on 8-bit output, not a perceptual score. Only the slow pan uses
approximate parallax alignment. Previews are never part of temporal scores.
"""
from pathlib import Path
import sys

import cv2
import numpy as np


# Left, top, width, height, nominal depth in cm. Fixed in both variants.
STREET = {
    'rear': (681, 496, 48, 30, 2503),
    'right': (984, 480, 84, 43, 2191),
    'near': (627, 428, 53, 62, 1658),
}
VIEWS = {
    'street': {**STREET, 'wall': (405, 271, 96, 94, 0)},
    'wires': {'wire on sky': (567, 550, 34, 85, 0), 'transformer': (667, 380, 127, 183, 0)},
    'tree': {'canopy': (554, 459, 115, 128, 0)},
    'facade': {'brackets': (709, 537, 64, 34, 0), 'window': (851, 255, 197, 155, 0)},
    'crossing': {'wires': (988, 123, 240, 181, 0), 'doors': (780, 603, 96, 76, 0)},
    'move': STREET,
    'taa': STREET,
}


def read_frame(path):
    image = cv2.imread(str(path))
    if image is None or image.shape != (1066, 1270, 3):
        raise ValueError(f'Invalid capture {path}')
    return image


def sample(image, box, offset):
    x, y, width, height, depth = box
    left = x - offset * 635.0 / depth if offset else x
    x0 = int(left)
    fraction = np.float32(left - x0)
    crop = image[y:y + height, x0:x0 + width + 1].astype(np.float32)
    return crop[:, :-1] * (1 - fraction) + crop[:, 1:] * fraction


def measure(root, label, mode):
    moving = label == 'move'
    count = 48 if moving else 32
    scores = {name: 0.0 for name in VIEWS[label]}
    full = 0.0
    first = previous = last = None
    for i in range(count):
        image = read_frame(root / f'{label}{mode}-{i:03}.png')
        current = {name: sample(image, box, i if moving else 0) for name, box in VIEWS[label].items()}
        if i == 0:
            first = image
        else:
            for name in current:
                scores[name] += float(np.abs(current[name] - previous[name]).mean())
            if not moving:
                full += cv2.norm(image, last, cv2.NORM_L1) / image.size
        last, previous = image, current
    if not moving:
        scores['full'] = full
    return first, {key: value / (count - 1) for key, value in scores.items()}


if __name__ == '__main__':
    root = Path(sys.argv[1])
    for view in VIEWS:
        _, off = measure(root, view, 0)
        reference, on = measure(root, view, 1)
        if view not in ('move', 'taa'):
            preview = read_frame(root / f'{view}2-000.png')
            # Sanity check for a missing map opt-in. The preview is a tinted
            # result, not an exact coverage mask, so do not score with it.
            if cv2.norm(reference, preview, cv2.NORM_L1) / reference.size < 0.5:
                raise ValueError(f'No visible environment preview for {view}')
        for key in off:
            print(f'{view:10} {key:12} {off[key]:.4f} -> {on[key]:.4f}')
