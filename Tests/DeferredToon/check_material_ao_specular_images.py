"""GPU regression for material AO leakage through direct highlight composition."""
import sys
from pathlib import Path
import numpy as np
from PIL import Image

root = Path(sys.argv[1]) if len(sys.argv) > 1 else Path('Project/test/Saved/Automation/MaterialAOSpecular')


def read(name):
    return np.asarray(Image.open(root / (name + '.png')).convert('RGB'), dtype=float) / 255


inside = (read('coverage').min(axis=2) > .99) & (read('material-valid').min(axis=2) > .99)
original = inside.copy()
for y, x in [(0, 1), (0, -1), (1, 0), (-1, 0)]:
    inside &= np.roll(original, (y, x), axis=(0, 1))
assert inside.sum() > 1000, 'Need fully affected supported surfaces'
levels = np.array([0, .3, .6, 1])
mask = read('mask')[:, :, 0]
t = levels[np.argmin(abs(mask[:, :, None] - levels), axis=2)][:, :, None]
for level in levels:
    assert (inside & (t[:, :, 0] == level)).sum() > 20, ('Missing highlight band', level)
errors = []


def near(name, expected, region=inside, tolerance=2.1 / 255):
    error = np.abs(read(name) - expected)[region]
    assert error.max() <= tolerance, (name, error.max(), error.mean())
    errors.append((name, error.mean() * 255))


def native_near(name, expected, region=inside):
    # Check a repeated baseline as well as parameter changes. Ignore rare isolated
    # native peak differences using BOTH the 99.99th percentile and mean;
    # stylized comparisons remain strict max-error checks.
    error = np.abs(read(name) - expected)[region]
    assert np.quantile(error, .9999) <= 2.1 / 255 and error.mean() < .1 / 255, (name, error.max(), error.mean())
    errors.append((name, error.mean() * 255))


near('raw-ao', .25)
near('endpoint-mask', read('mask'))
near('endpoint-gray-preview', read('material') * t * .25)
for path in ['endpoint', 'fallback', 'native']:
    base = read(path + '-base')
    # Screenshots clip HDR. Check native radiance only where the baseline is not clipped.
    region = inside & (base.max(axis=2) < .95)
    assert (region & (t[:, :, 0] > 0)).sum() > 100, path
    near(path + '-gray', base * .25, region)
    near(path + '-hard', 0, region)
    near(path + '-half', base * .5, region)
    if path != 'fallback':
        compare = native_near if path == 'native' else near
        compare(path + '-zero-strength', base)
        compare(path + '-neutral', base)
native_near('native-repeat', read('native-base'))
near('endpoint-exposure', read('endpoint-gray'))
native_source = read('native-source')
assert (inside & (native_source.min(axis=2) > .02) & (native_source.max(axis=2) < .8)).sum() > 100
native_half = read('native-other-half-base')
near('native-other-half-gray', native_half * .25, inside & (native_half.max(axis=2) < .95))
# Ensure native Other Lighting Weight was preserved, not forced to full intensity.
# Measure the captured constant diffuse instead of assuming screenshot encoding
# reproduces the authored decimal RGB exactly.
base_color = np.median(read('endpoint-base')[inside & (t[:, :, 0] == 0)], axis=0)
region = inside & (read('native-base').max(axis=2) < .9)
native_near('native-other-half-base', base_color + (read('native-base') - base_color) * .5, region)
emission_delta = read('endpoint-emission-base') - read('endpoint-base')
assert emission_delta[inside & (t[:, :, 0] == 0)].mean() > .005
near('endpoint-emission-gray', read('endpoint-gray') + emission_delta)
for layer in ['emission', 'environment']:
    base = read(layer + '-base')
    lit = inside & (base.max(axis=2) > 2 / 255)
    assert lit.sum() > 100 and base[lit].mean() > .005, layer + ' fixture must be nonzero'
    # Native environment capture has its own small frame-to-frame variation;
    # use the same tight percentile/mean constraints as native direct specular.
    compare = native_near if layer == 'environment' else near
    compare(layer + '-hard', base)
print('MATERIAL_AO_SPECULAR_PASS:', inside.sum(), 'pixels; endpoint/fallback/native, four bands, '
      'gray/binary/strength/neutral/exposure, Other weight and emission/environment exclusion; '
      'worst mean error', max(value for _, value in errors), '/255')
