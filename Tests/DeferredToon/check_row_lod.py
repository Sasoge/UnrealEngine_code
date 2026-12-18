"""Compare normal PIE captures from verify_row_lod_editor.py using NumPy and OpenCV."""
from pathlib import Path
import sys

import cv2
import numpy as np

root = Path(sys.argv[1])
# Left, top, width, height, depth in cm. For the pan we shift each box by
# the approximate screen displacement at that depth, retaining subpixel shifts.
regions = [('rear', 681, 496, 48, 30, 2503), ('right', 984, 480, 84, 43, 2191),
           ('near control', 627, 428, 53, 62, 1658)]


def measure(label):
    moving = label.startswith('pan')
    samples = []
    for i in range(48 if moving else 32):
        file = root / f'{label}-{i:03}.png'
        frame = cv2.imread(str(file))
        if frame is None or frame.shape != (1066, 1270, 3):
            raise ValueError(file)
        boxes = []
        for _, x, y, w, h, depth in regions:
            position = x - (i * 635.0 / depth if moving else 0.0)
            left = int(position)
            t = position - left
            boxes.append((1 - t)*frame[y:y+h, left:left+w] + t*frame[y:y+h, left+1:left+w+1])
        samples.append(boxes)
    return np.array([np.abs(np.diff(np.stack(stack), axis=0)).mean() for stack in zip(*samples)])


for test, before, after in [('TSR static', 'stop0', 'stop1'), ('TSR pan', 'pan0', 'pan1'), ('TAA static', 'off', 'on')]:
    original, grouped = measure(before), measure(after)
    for (region, *_), a, b in zip(regions, original, grouped):
        print(f'{test} {region} {a:.3f} -> {b:.3f}')
