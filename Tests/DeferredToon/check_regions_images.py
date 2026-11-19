"""Check region union, ownership, world texture continuity and overlay output.

Input is one complete verify_regions_editor.py capture folder. Use --tsr for
the optional -regiontsr run. Comparisons include negative controls so a missing
style or an inactive palette cannot silently pass the ownership assertions.
"""
import argparse
import json
from pathlib import Path
import numpy as np
from PIL import Image

parser = argparse.ArgumentParser()
parser.add_argument('images', type=Path)
parser.add_argument('--tsr', action='store_true')
args = parser.parse_args()
results = {}


def difference(a, b, sample=0):
    def read(name):
        return np.asarray(Image.open(args.images / f'{name}-{sample:03d}.png').convert('RGB'), dtype=np.int16)
    x, y = read(a), read(b)
    assert x.shape == y.shape == (540, 960, 3)
    d = np.abs(x - y)
    result = {'mean_8bit_error': float(d.mean()), 'max': int(d.max()),
              'changed_pixels': int(np.any(d != 0, axis=-1).sum())}
    results[f'{a} vs {b} [{sample}]'] = result
    return result


if (args.images / 'seam-blue-000.png').exists():
    def read(name):
        with Image.open(args.images / f'seam-{name}-000.png') as image:
            return np.asarray(image.convert('RGB'))
    blue, red = read('blue'), read('red')
    distinct = np.any(blue != red, axis=2)
    owners = []
    for name in ('blue-front', 'red-front'):
        pixels = read(name)
        is_blue = np.all(pixels == blue, axis=2)
        is_red = np.all(pixels == red, axis=2)
        assert (is_blue & distinct).sum() > 1000 and (is_red & distinct).sum() > 1000
        errors = int((~(is_blue | is_red)).sum())
        results[name] = {'pixels_matching_neither_style': errors}
        owners.append(is_blue)
    assert np.sum(owners[0] != owners[1]) > 1000, 'Priority did not move the boundary'
    print(results)
    assert not any(v['pixels_matching_neither_style'] for v in results.values()), results
elif args.tsr:
    # TSR sequences start at different jitter phases. Compare the shared-frame
    # result with the single-region reference, allowing reconstruction noise.
    pairs = [('tsr-single', 'tsr-touching', 0)] + [
        ('tsr-moving-single', 'tsr-moving-touching', i) for i in range(8)]
    for a, b, i in pairs:
        d = difference(a, b, i)
        assert d['mean_8bit_error'] < .5, (a, b, i, d)
else:
    pairs = [('single', 'duplicates'), ('single', 'unequal-weights'),
             ('single', 'split'), ('texture-single', 'texture-split'),
             ('texture-single', 'texture-touching'), ('single', 'priority-blue'),
             ('priority-red', 'red-reference'), ('priority-red', 'priority-red-unbatched'),
             ('mixed-duplicates', 'mixed-reference')]
    for a, b in pairs:
        assert difference(a, b)['max'] == 0, (a, b)
    # Two half-opacity overlays versus one .75 overlay: separate render targets
    # can round intermediate HDR values, but must preserve the same composition.
    d = difference('overlay-two', 'overlay-reference')
    # SM5 uses two draws, including an intermediate scene-color write. In the
    # fixture's HDR format that rounding can affect whole flat-color regions.
    assert d['mean_8bit_error'] < 1 and d['max'] <= 4, d
    # Region coverage integrates four subpixels; legacy uses fwidth/smoothstep.
    # Minor boundary differences are expected, broad changes are not.
    d = difference('feather-region', 'feather-overlay')
    assert d['mean_8bit_error'] < .05 and d['changed_pixels'] < 3000, d
    for a, b in [('single', 'priority-red'), ('single', 'texture-single')]:
        d = difference(a, b)
        assert d['mean_8bit_error'] > 1 and d['changed_pixels'] > 10000, (a, b, d)

(args.images / 'comparison.json').write_text(json.dumps(results, indent=2), encoding='utf-8')
print(json.dumps(results, indent=2))
print('PASS: region composition' + (' with TSR' if args.tsr else ' and negative controls'))
