"""Compare actual output against lerp of independently captured base, endpoint and bands."""
import sys
from pathlib import Path
import numpy as np
from PIL import Image

root = Path(sys.argv[1]) if len(sys.argv) > 1 else Path('Project/test/Saved/Automation/MaterialHighlightBlend')


def read(name):
    return np.asarray(Image.open(root / (name + '.png')).convert('RGB'), dtype=float) / 255


inside = read('coverage')[:, :, 0] > .999
assert inside.sum() > 1000, 'Need fully affected surfaces'
raw_mask = read('mask')[:, :, 0]
levels = np.array([0, .3, .6, 1])
assert np.max(np.min(abs(raw_mask[inside, None] - levels), axis=1)) < .012
# Use ideal discrete band values, avoiding screenshot UNORM roundoff in the reference.
t = levels[np.argmin(abs(raw_mask[:, :, None] - levels), axis=2)][:, :, None]
for value in levels:
    assert (inside & (t[:, :, 0] == value)).sum() > 20, ('Missing band', value)
h = read('material')
base = read('base')


def near(name, expected, region=inside, tolerance=2.1 / 255):
    error = np.abs(read(name) - expected)[region]
    assert error.max() <= tolerance, (name, error.max(), error.mean())


expected = base * (1 - t) + h * t
for name in ['blend', 'box-color-ignored', 'box-mode-ignored', 'preexposure']:
    near(name, expected)
near('half-strength', base * (1 - t * .5) + h * t * .5)
strong = np.minimum(t * 3, 1)
near('strong-clamped', base * (1 - strong) + h * strong)
near('target-contribution', h * t)
near('black-target', base * (1 - t))
near('changed-base-blend', read('changed-base') * (1 - t) + h * t)
retained_base = read('retained-base')
unclipped = inside & (retained_base.max(axis=2) < .95)
assert unclipped.sum() > 1000
near('retained-base-blend', retained_base * (1 - t) + h * t, unclipped, 3 / 255)
near('fallback', read('fallback-base') + read('fallback-contribution'))
single = (read('single-mask')[:, :, :1] > .5).astype(float)
near('single-blend', base * (1 - single) + h * single)
near('no-light', base)
native_delta = np.abs(read('native-with-node') - read('native-without-node'))[inside]
assert np.quantile(native_delta, .999) <= 2 / 255 and native_delta.mean() < .1 / 255, 'Native mode changed'
print('MATERIAL_HIGHLIGHT_BLEND_PASS: four levels, endpoint/base interpolation, box independence, strength, exposure, black, retained lighting, fallback, single band, zero light, native')
