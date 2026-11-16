"""Validate tiled/full-scan parity and extract paired region GPU timings.

Usage: check_region_tiles_images.py IMAGE_FOLDER --log EDITOR_LOG [--tsr|--perf]
TSR additionally requires --control FOLDER from -regiontiletsr -regiontileselftest.
Statistics cover candidate generation + selection only, not the whole frame.
"""
import argparse
import json
import re
import statistics
from pathlib import Path
import numpy as np
from PIL import Image

parser = argparse.ArgumentParser()
parser.add_argument('images', type=Path)
parser.add_argument('--log', type=Path, required=True)
parser.add_argument('--tsr', action='store_true')
parser.add_argument('--perf', action='store_true')
parser.add_argument('--control', type=Path)
args = parser.parse_args()
results = {'images': {}, 'gpu_ms': {}}

files = sorted(args.images.glob('*-tiles0-*.png'))
assert len(files) == (9 if args.tsr or args.perf else 10), 'Incomplete fixture capture'
for a in files:
    b = a.with_name(a.name.replace('-tiles0-', '-tiles2-'))
    x = np.asarray(Image.open(a).convert('RGB'), dtype=np.int16)
    y = np.asarray(Image.open(b).convert('RGB'), dtype=np.int16)
    assert x.shape == y.shape == (540, 960, 3)
    d = np.abs(x-y)
    result = {'mean_8bit_error': float(d.mean()), 'max': int(d.max()),
              'changed_pixels': int(np.any(d != 0, axis=-1).sum())}
    results['images'][a.stem] = result
    if args.tsr:
        # Sequence positions use different jitter/history phases. Compare each
        # position to the identical full-scan control, not an arbitrary tolerance.
        assert args.control, 'TSR comparison requires the repeated full-scan control'
        cx = np.asarray(Image.open(args.control / a.name).convert('RGB'), dtype=np.int16)
        cy = np.asarray(Image.open(args.control / b.name).convert('RGB'), dtype=np.int16)
        result['control_max_error'] = int(max(np.abs(x-cx).max(), np.abs(y-cy).max()))
        assert result['control_max_error'] == 0, (a, result)
    else:
        assert result['max'] == 0, (a, result)

# Prevent a no-op/all-black fixture from passing by comparing distinct layouts.
if not args.tsr:
    candidates = [p for p in files if 'n8-' in p.name or 'n128-' in p.name]
    assert len(candidates) >= 2
    x = np.asarray(Image.open(candidates[0]).convert('RGB'), dtype=np.int16)
    y = np.asarray(Image.open(candidates[-1]).convert('RGB'), dtype=np.int16)
    assert np.abs(x-y).mean() > .1, 'Fixture did not exercise changing region coverage'

phase = None
for line in args.log.read_text(encoding='utf-8-sig').splitlines():
    if 'OUTLINE_TEMPORAL_PHASE: ' in line:
        phase = line.split('OUTLINE_TEMPORAL_PHASE: ')[1].strip()
    if phase is None: continue
    kind = ('candidates' if 'DeferredToon Region Tile Candidates (' in line
            else 'selection' if 'DeferredToon Region Selection ' in line else None)
    if kind:
        times = re.findall(r'([\d.]+) ms', line)
        if times: results['gpu_ms'].setdefault(phase, {}).setdefault(kind, []).append(float(times[0]))
for phase, times in results['gpu_ms'].items():
    assert times.get('selection'), phase
    if 'tiles2' in phase: assert times.get('candidates'), phase
    times['median_region_total'] = sum(statistics.median(v) for v in list(times.values()))
assert results['gpu_ms'], 'No GPU timing evidence'
(args.images / 'tile-comparison.json').write_text(json.dumps(results, indent=2), encoding='utf-8')
print('PASS:', len(files), 'paired images')
for phase, times in results['gpu_ms'].items():
    print(phase, round(times['median_region_total'], 4), 'ms (candidate generation + selection)')
