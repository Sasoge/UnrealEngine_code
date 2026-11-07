"""Assert rendered colors belong to three explicit endpoints after all projections."""
from pathlib import Path
import json
import sys
import numpy as np
from PIL import Image, ImageFilter

root = Path(sys.argv[1]) if len(sys.argv) > 1 else Path('Project/test/Saved/Automation/ShadowTexturePalette')
palettes = json.loads((root / 'palettes.json').read_text(encoding='utf-8'))

def read(name): return np.asarray(Image.open(root / (name + '.png')).convert('RGB'), dtype=float) / 255

region = np.zeros(read('coverage').shape[:2], dtype=bool)
region[50:-50, 50:-50] = True
region &= read('coverage')[:, :, 0] > .98
assert region.sum() > 100000
slope_coverage = Image.fromarray(np.uint8(read('slope-coverage')[:, :, 0] > .99) * 255).filter(ImageFilter.MinFilter(5))
slope_region = region & (np.asarray(slope_coverage) == 255)
assert slope_region.sum() > 100000

def palette_error(name, key):
    sample_region = slope_region if name == 'slope' else region
    distances = np.abs(read(name)[sample_region, None, :] - np.array(palettes[key])[None, :, :]).max(axis=2)
    error = distances.min(axis=1)
    assert error.max() < 4 / 255, (name, 'Colors outside palette', error.max())
    counts = np.bincount(distances.argmin(axis=1), minlength=3)
    assert counts.min() > 100, (name, 'Expected all three levels', counts)
    return counts.tolist()

counts = {}
for name in ['palette', 'repeat', 'no-variation', 'slope', 'restored']:
    counts[name] = palette_error(name, 'fixture')
counts['manual'] = palette_error('manual', 'manual')
counts['reference-on'] = palette_error('reference-on', 'reference')
for name in ['mixed', 'slope-mixed']:
    sample_region = slope_region if name == 'slope-mixed' else region
    distances = np.abs(read(name)[sample_region, None, :] - np.array(palettes['fixture'])[None, :, :]).max(axis=2).min(axis=1)
    assert (distances > .025).mean() > .2, ('Fixture must contain mixed intermediate colors', name)
for a, b in [('palette', 'repeat'), ('palette', 'restored'), ('reference-off', 'reference-restored'),
             ('scope-mask', 'scope-mask-after'), ('alpha-off', 'alpha-on')]:
    assert np.abs(read(a) - read(b))[region].max() < 2 / 255, (a, b)
mask = read('scope-mask')[:, :, 0]
lit, dark = region & (mask > .99), region & (mask < .01)
assert lit.sum() > 10000 and dark.sum() > 500
assert np.abs(read('scope-on') - read('scope-off'))[lit].max() < 2 / 255
assert np.abs(read('scope-on') - read('scope-off'))[dark].mean() > .005
assert np.ptp(read('alpha-on')[region, 0]) > .1, 'Alpha fixture must contain partial coverage'
print('SHADOW_TEXTURE_PALETTE_PASS: exact palette endpoints, triplanar slope, alpha, scope, stability and restoration;', counts)
