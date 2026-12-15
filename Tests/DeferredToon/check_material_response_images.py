"""Check the PNGs from verify_material_response_editor.py. Requires numpy and opencv-python."""
import sys
from pathlib import Path

import cv2
import numpy as np

folder = Path(sys.argv[1])
centers = range(100, 1400, 200)


def read(name):
    image = cv2.imread(str(folder / (name + ".png")), cv2.IMREAD_COLOR)
    assert image is not None and image.shape == (600, 1400, 3), name
    return image[:, :, ::-1].astype(np.float32)


def error(a, b, mask=None):
    delta = np.abs(read(a) - read(b)).mean(axis=2)
    values = []
    for x in centers:
        roi = np.s_[250:351, x-30:x+30]
        samples = delta[roi] if mask is None else delta[roi][mask[roi]]
        assert samples.size > 150, (a, x)
        values.append(samples.mean())
    print(a, b, np.round(values, 2))
    return np.array(values)


def check_centers(name, expected):
    actual = read(name)[300, list(centers)]
    assert np.max(np.abs(actual - expected)) < 6, (name, actual)


check_centers("classes", [[15,15,15], [51,107,255], [255,148,10], [10,219,26],
                          [10,219,255], [255,31,46], [166,10,255]])
check_centers("weights", [[204,204,0], [204,204,0], [0,255,0], [204,204,0],
                          [255,0,0], [204,204,0], [0,0,0]])
check_centers("ao", 255 * .63)
assert error("equal", "original").max() < 1
assert error("single", "batch").max() < 1
for a, b in [("batch", "original"), ("far", "far_original")]:
    diff = error(a, b)
    assert diff[[0,1,3]].max() < 1 and diff[[2,4,5,6]].min() > 10
# Omit the reconstructed transition and allow for screenshot quantization.
bands = read("bands")[:, :, 0]
kernel = np.ones((9,9), np.uint8)
lit = cv2.erode((bands > 30).astype(np.uint8), kernel) > 0
dark = cv2.erode((bands < 5).astype(np.uint8), kernel) > 0
for name, changed, unchanged in [("lit", lit, dark), ("shadow", dark, lit)]:
    assert error(name, "original", changed).min() > 10
    assert error(name, "original", unchanged).max() < 2
print("Material responses passed")
