"""Assert visibility-before-cap and empty-view output using the paired fixture captures."""
import argparse
import json
from pathlib import Path
import numpy as np
from PIL import Image

parser = argparse.ArgumentParser()
parser.add_argument('images', type=Path)
args = parser.parse_args()
result = {}

def difference(a, b):
    x = np.asarray(Image.open(args.images / (a + '-000.png')).convert('RGB'), dtype=np.int16)
    y = np.asarray(Image.open(args.images / (b + '-000.png')).convert('RGB'), dtype=np.int16)
    assert x.shape == y.shape == (540, 960, 3)
    d = np.abs(x - y)
    values = {'mean_8bit_error': float(d.mean()), 'max': int(d.max()),
              'changed_pixels': int(np.any(d != 0, axis=-1).sum())}
    result[a + ' vs ' + b] = values
    return values

for a, b in [('baseline-cap1', 'blockers-cap1'),
             ('baseline-cap1', 'blockers-cap16'),
             ('unculled-cap1', 'none-visible')]:
    assert difference(a, b)['max'] == 0, 'Unexpected output difference: ' + a + ' vs ' + b
# Culling disabled is the negative control: the zero-weight highest-priority
# region consumes the cap, reproducing the missing-style symptom on purpose.
assert difference('baseline-cap1', 'unculled-cap1')['changed_pixels'] > 10000, 'Fixture did not exercise visible grading'
(args.images / 'comparison.json').write_text(json.dumps(result, indent=2), encoding='utf-8')
print(json.dumps(result, indent=2))
print('PASS: visible selection, cap parity and empty view')
