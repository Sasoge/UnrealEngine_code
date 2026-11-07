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

# Coverage must select either the original or brighter result, not blend them.
half = read('varied-half')
to_original = np.abs(half - periodic).max(axis=2)
to_brighter = np.abs(half - varied).max(axis=2)
assert np.minimum(to_original, to_brighter)[region].max() < 2 / 255
changed = region & (np.abs(periodic - varied).max(axis=2) > .03)
fraction_selected = (to_brighter[changed] < 2 / 255).mean()
assert .1 < fraction_selected < .9, ('Partial coverage ineffective', fraction_selected)

# B is independently sampled from a baked offset copy. Compare actual filtered
# RGB values, rather than reproducing the shader's UV/noise implementation.
a, b, selected = read('selection-a'), read('selection-b'), read('selection-brighter')
luma = np.array([.2126, .7152, .0722])
la, lb = a @ luma, b @ luma
expected = np.where((lb > la)[:, :, None], b, a)
unambiguous = region & (np.abs(lb - la) > 3 / 255)
assert unambiguous.sum() > 100000
selection_error = np.abs(selected - expected)[unambiguous]
assert selection_error.max() < 4 / 255, ('Brighter whole-color selection', selection_error.max())
assert (selected @ luma - la)[region].min() > -2 / 255, 'Opaque texture became darker'
half = read('selection-half')
assert np.minimum(np.abs(half - a).max(axis=2), np.abs(half - selected).max(axis=2))[region].max() < 2 / 255, 'Coverage invented new colors'
near('selection-a', 'selection-a-restored')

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
# Selection joins both layers' coverage and therefore also keeps both sets of
# filtered edges. Mean edge color need not match a single-layer baseline. Verify
# that edge amplitude is not amplified and no broad green regions are invented.
baseline_green_max = read('alpha-off')[region, 1].max()
assert alpha[:, 1].max() < baseline_green_max + 2 / 255
assert np.quantile(alpha[:, 1], .90) < 2 / 255 and alpha[:, 2].max() < 2 / 255

# Independently rendered alpha A/B must match the complete selected RGBA after
# composition over black. Hidden green at alpha=0 must never erase visible red.
aa, ab, chosen = read('alpha-selection-a'), read('alpha-selection-b'), read('alpha-selection-brighter')
assert np.minimum(np.abs(chosen - aa).max(axis=2), np.abs(chosen - ab).max(axis=2))[region].max() < 4 / 255
# Exclude partially transparent filtered edges: their unassociated RGB can be
# brighter than opaque red, and selecting their complete RGBA is intentional.
opaque = region & (((aa[:, :, 0] > .99) & (ab.max(axis=2) < 1 / 255))
                   | ((ab[:, :, 0] > .99) & (aa.max(axis=2) < 1 / 255))
                   | ((aa[:, :, 0] > .99) & (ab[:, :, 0] > .99)))
assert opaque.sum() > 100000
assert chosen[:, :, 0][opaque].min() > .98, 'Hidden RGB replaced visible red'
empty = region & (np.maximum(aa, ab).max(axis=2) < 1 / 255)
assert empty.sum() > 10000
assert chosen[empty].max() < 2 / 255, 'Transparent samples became visible'
print(f'SHADOW_TEXTURE_VARIATION_PASS: repeat lag={lag}px, error {old_error:.5f} -> {new_error:.5f}; camera match={best}; whole-color error={selection_error.max():.5f}, partial coverage={fraction_selected:.3f}; band scope, alpha, controls, restoration and both output modes passed')
