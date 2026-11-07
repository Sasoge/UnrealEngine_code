"""Prove source-color restoration happens before triplanar weighting."""
from pathlib import Path
from itertools import combinations_with_replacement
import json
import sys
import numpy as np
from PIL import Image, ImageFilter

root = Path(sys.argv[1]) if len(sys.argv) > 1 else Path('Project/test/Saved/Automation/ShadowTextureSourceColors')
colors = json.loads((root / 'colors.json').read_text(encoding='utf-8'))
def read(name): return np.asarray(Image.open(root / (name + '.png')).convert('RGB'), dtype=float) / 255

region = np.zeros(read('coverage').shape[:2], dtype=bool)
region[50:-50, 50:-50] = True
region &= read('coverage')[:, :, 0] > .98
assert region.sum() > 100000
slope_coverage = Image.fromarray(np.uint8(read('slope-coverage')[:, :, 0] > .99) * 255).filter(ImageFilter.MinFilter(5))
slope_region = region & (np.asarray(slope_coverage) == 255)
assert slope_region.sum() > 100000

def distances(image, expected, selection=region):
    return np.abs(image[selection, None, :] - np.array(expected)[None, :, :]).max(axis=2)

def check_endpoints(name, expected, selection=region):
    d = distances(read(name), expected, selection)
    assert d.min(axis=1).max() < 4 / 255, (name, 'Unexpected colors', d.min(axis=1).max())
    counts = np.bincount(d.argmin(axis=1), minlength=len(expected))
    assert counts.min() > 100, (name, 'Unused source color', counts)
    return counts.tolist()

counts = {}
for name in ['preserved', 'repeat', 'no-variation', 'restored']:
    counts[name] = check_endpoints(name, colors['fixture'])
counts['replacement'] = check_endpoints('replacement', colors['replacement'])
counts['reference-on'] = check_endpoints('reference-on', colors['reference'])

# At 45 degrees the two contributing projections are weighted 50/50. This
# must yield their six pairwise source-color averages, not a final 3-color snap.
pairs = [(np.array(a) + np.array(b)) * .5 for a, b in combinations_with_replacement(colors['fixture'], 2)]
counts['slope'] = check_endpoints('slope', pairs, slope_region)
assert (distances(read('slope'), colors['fixture'], slope_region).min(axis=1) > .025).mean() > .1, 'Quantization was incorrectly applied after projection'
for name in ['mixed', 'slope-mixed']:
    selection = slope_region if name == 'slope-mixed' else region
    assert (distances(read(name), colors['fixture'], selection).min(axis=1) > .025).mean() > .2

for a, b in [('preserved', 'repeat'), ('preserved', 'restored'), ('reference-on', 'reference-restored'),
             ('scope-mask', 'scope-mask-after'), ('alpha-off', 'alpha-on'), ('missing-off', 'missing-on')]:
    assert np.abs(read(a) - read(b))[region].max() < 2 / 255, (a, b)
mask = read('scope-mask')[:, :, 0]
lit, dark = region & (mask > .99), region & (mask < .01)
assert lit.sum() > 10000 and dark.sum() > 500
assert np.abs(read('scope-on') - read('scope-off'))[lit].max() < 2 / 255
assert np.abs(read('scope-on') - read('scope-off'))[dark].mean() > .005
assert np.ptp(read('alpha-on')[region, 0]) > .1
print('SHADOW_SOURCE_COLORS_PASS: automatic source colors, pre-projection order, alpha, scope, fallback and restoration;', counts)
