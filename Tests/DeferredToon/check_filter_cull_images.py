"""Compare static no-AA fixture images, including nonempty coverage controls."""
import argparse
import json
from pathlib import Path
import numpy as np
from PIL import Image

p = argparse.ArgumentParser()
p.add_argument('directory',type=Path)
p.add_argument('--control',type=Path,help='Same sequence with -filtercontrol (both phases use the reference path)')
args = p.parse_args()
root = args.directory
names = json.loads((root/'pairs.json').read_text())
def read(name): return np.asarray(Image.open(root/(name+'.png')).convert('RGB')).astype(np.int16)
results = {}
for name in names:
    a,b = read(name+'-0'), read(name+'-1')
    diff = np.abs(a-b)
    results[name] = dict(mean=float(diff.mean()), maximum=int(diff.max()), changed_pixels=int(np.any(diff,axis=2).sum()))
    if args.control:
        # Decal edge colors vary with the sequence even with no AA. Compare
        # identical sequence positions, rather than accepting a wider tolerance.
        control_max = max(int(np.abs(read(name+'-'+str(i)) - np.asarray(
            Image.open(args.control/(name+'-'+str(i)+'.png')).convert('RGB')).astype(np.int16)).max()) for i in (0,1))
        results[name]['control_max'] = control_max
        assert control_max == 0, (name,results[name])
    else:
        assert not diff.any(), (name,results[name])
# Reject a fixture where the filters/masks produced nothing in both paths.
ao = read('ao-1')
assert (ao < 20).all(axis=2).sum() > 100 and (ao > 230).all(axis=2).sum() > 100
receiver = read('receiver-1')
gray = receiver.mean(axis=2)
assert (gray < 5).sum() > 100 and (gray > 240).sum() > 100
assert ((gray > 40) & (gray < 200)).sum() > 100, 'No partial-opacity decal coverage'
for variant in ('mesh','decal','all'):
    assert np.abs(read('hard-'+variant+'-1') - read('hard-none-1')).mean() > .01, variant
(root/'comparison.json').write_text(json.dumps(results,indent=2),encoding='utf-8')
print(json.dumps(results,indent=2))
