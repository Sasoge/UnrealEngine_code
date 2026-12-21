"""Compare full and tiled region lookup; sum each frame's complete style shading draws.

Usage: python check_region_shading_images.py FOLDER --log LOG [--perf]
TSR: --tsr --control FOLDER from identical -regionshadetsr -regionshadecontrol run.
"""
import argparse
import json
import re
import statistics
from pathlib import Path
import numpy as np
from PIL import Image

p = argparse.ArgumentParser()
p.add_argument('images', type=Path)
p.add_argument('--log', type=Path, required=True)
p.add_argument('--tsr', action='store_true')
p.add_argument('--perf', action='store_true')
p.add_argument('--control', type=Path)
a = p.parse_args()
result = {'images': {}, 'shading_gpu_ms': {}}
files = sorted(a.images.glob('*-tiles0-*.png'))
assert len(files) == (9 if a.tsr else 12 if a.perf else 19), len(files)
for f in files:
    other = f.with_name(f.name.replace('-tiles0-', '-tiles1-'))
    x = np.array(Image.open(f).convert('RGB'), dtype=np.int16)
    y = np.array(Image.open(other).convert('RGB'), dtype=np.int16)
    assert x.shape == y.shape == (540,960,3)
    d = abs(x-y)
    r = {'max': int(d.max()), 'mean': float(d.mean()), 'changed_pixels': int(np.any(d,axis=-1).sum())}
    result['images'][f.stem] = r
    if a.tsr:
        assert a.control
        r['control_max'] = max(int(abs(x-np.array(Image.open(a.control/f.name).convert('RGB'),dtype=np.int16)).max()),
                               int(abs(y-np.array(Image.open(a.control/other.name).convert('RGB'),dtype=np.int16)).max()))
        assert r['control_max'] == 0, (f,r)
    else:
        assert r['max'] == 0, (f,r)
if not a.tsr:
    first = next(f for f in files if '-s1-' in f.name)
    last = next(f for f in files if '-s16-' in f.name)
    assert abs(np.array(Image.open(first),dtype=int)-np.array(Image.open(last),dtype=int)).mean() > .1

phase = None
captures = []
log = a.log.read_text(encoding='utf-8-sig')
assert 'OUTLINE_TEMPORAL_PASS:' in log and 'OUTLINE_TEMPORAL_FAILED:' not in log, 'Fixture did not complete'
def flush():
    if phase and captures:
        result['shading_gpu_ms'].setdefault(phase, []).append(sum(captures))
        captures.clear()
for line in log.splitlines():
    if 'OUTLINE_TEMPORAL_PHASE: ' in line:
        flush()
        phase = line.split('OUTLINE_TEMPORAL_PHASE: ')[1].strip()
    # A single engine tick can render the PIE viewport twice (ordinary draw and
    # the fixture's explicit DrawFrame). Sum batches per view-family invocation,
    # never add two rendered views together and call that a single-view cost.
    if 'GPU Profile' in line or 'SceneRender - ViewFamilies' in line or 'ProfileGPU' in line and 'Cmd:' in line:
        flush()
    if 'DeferredToonVolumes ' in line and ('FullEval' in line or 'RegionCull' in line):
        times = re.findall(r'([\d.]+) ms',line)
        if times: captures.append(float(times[0]))
flush()
assert result['shading_gpu_ms'], 'No shading GPU captures'
result['median_shading_gpu_ms'] = {k:statistics.median(v) for k,v in result['shading_gpu_ms'].items()}
(a.images/'shading-comparison.json').write_text(json.dumps(result,indent=2),encoding='utf-8')
print('PASS',len(files),'paired images')
for k,v in result['median_shading_gpu_ms'].items(): print(k,round(v,4),'ms (style shading only)')
