"""Check actual rendered pattern, stability, alpha and band isolation."""
from pathlib import Path
import sys
import numpy as np
from PIL import Image

root = Path(sys.argv[1]) if len(sys.argv) > 1 else Path('Project/test/Saved/Automation/ShadowTextureVariation')

def read(name):
    return np.asarray(Image.open(root / (name + '.png')).convert('RGB'), dtype=float) / 255

region = np.zeros(read('coverage').shape[:2], dtype=bool)
region[30:-30, 30:-30] = True
region &= read('coverage')[:, :, 0] > .98
assert region.sum() > 100000, 'Flat receiver not covering the fixture'

def near(a, b, mask=region, tolerance=2 / 255):
    delta = np.abs(read(a) - read(b))[mask]
    assert delta.max() <= tolerance, (a, b, delta.max(), delta.mean())

near('varied', 'varied-repeat')
near('varied', 'varied-restored')
near('periodic', 'periodic-restored')
near('constant-off', 'constant-on')
near('missing-off', 'missing-on')
near('scope-mask', 'scope-mask-after')
near('scope-on', 'grade-on')

periodic, varied = read('periodic'), read('varied')
assert np.abs(varied - periodic)[region].mean() > .02, 'Variation did not affect the patterned texture'
for name in ['scale-change', 'rotation-change']:
    assert np.abs(read(name) - varied)[region].mean() > .005, name
assert np.abs(read('reference-on') - read('reference-off'))[region].mean() > .002, 'Reference image unchanged'

# With opaque inputs, variation strength should interpolate continuously without overshoot.
half_error = np.abs(read('varied-half') - (periodic + varied) * .5)[region]
assert half_error.max() < 2 / 255, ('Half strength', half_error.max())

# Find the original screen-space repeat distance on the top-down flat receiver.
# Evaluate repetition directly from pixels, without reimplementing the shader noise.
def repeat_error(image, dx):
    return np.abs(image[60:-60, 60+dx:-60] - image[60:-60, 60:-60-dx]).mean()

lags = range(25, 240)
lag = min(lags, key=lambda dx: repeat_error(periodic, dx))
old_error, new_error = repeat_error(periodic, lag), repeat_error(varied, lag)
assert old_error < .04, ('No clear baseline repetition', lag, old_error)
assert new_error > old_error + .015, ('Repeated pattern not reduced', lag, old_error, new_error)

# Translation should move the stable box-local pattern, not regenerate it.
moved = read('varied-camera')
errors = []
for axis in [0, 1]:
    for shift in range(-100, 101):
        if shift == 0:
            continue
        aligned = np.roll(moved, shift, axis=axis)
        errors.append((np.abs(aligned[110:-110, 110:-110] - varied[110:-110, 110:-110]).mean(), axis, shift))
best = min(errors)
assert best[0] < .04, ('Camera-stable projection failed', best)

mask = read('scope-mask')[:, :, 0]
lit = region & (mask > .99)
dark = region & (mask < .01)
assert lit.sum() > 10000 and dark.sum() > 500, ('Missing lit/shadow samples', lit.sum(), dark.sum())
near('scope-off', 'scope-on', lit)
assert np.abs(read('scope-off') - read('scope-on'))[dark].mean() > .005

alpha = read('alpha')[region]
assert alpha[:, 0].max() > .8 and alpha[:, 0].min() < .1, 'Alpha coverage test is ineffective'
# Bilinear source filtering already mixes hidden RGB at alpha edges. The second
# layer must not introduce broad green contamination beyond that baseline.
baseline_green = read('alpha-off')[region, 1].mean()
assert alpha[:, 1].mean() < baseline_green + .002, ('Cross-layer alpha leakage', baseline_green, alpha[:, 1].mean())
assert np.quantile(alpha[:, 1], .90) < 2 / 255 and alpha[:, 2].max() < 2 / 255
print(f'SHADOW_TEXTURE_VARIATION_PASS: repeat lag={lag}px, error {old_error:.5f} -> {new_error:.5f}; camera match={best}; band scope, alpha, controls, restoration and both output modes passed')
