"""Quantify five-band stability and settling from real ordinary PIE frames.

Reports both stateless brackets. Movement includes real image changes; only the
stationary tail is a flicker metric. No claim about reflected-hit reprojection.
"""
from pathlib import Path
import argparse
import json
import re
import cv2
import numpy as np

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('root', type=Path)
parser.add_argument('--engine-log', type=Path, help='Verify the actual runtime shader platform, not the fixture name')
parser.add_argument('--shader-platform', choices=('PCD3D_SM5', 'PCD3D_SM6'))
parser.add_argument('--rhi', choices=('D3D11', 'D3D12'))
args = parser.parse_args()
if bool(args.engine_log) != bool(args.shader_platform) or (args.rhi and not args.engine_log):
    parser.error('--engine-log and --shader-platform must be supplied together; --rhi requires them')
root = args.root


def load(name, count, color=False):
    paths = sorted(root.glob(name + '-[0-9]*.png'))
    assert len(paths) == count, (name, len(paths))
    a = np.array([cv2.imread(str(p), cv2.IMREAD_COLOR if color else cv2.IMREAD_GRAYSCALE) for p in paths])
    assert a.shape[1:3] == (540, 960), (name, a.shape)
    return a


def stats(a):
    values = np.unique(a)
    assert 1 < len(values) <= 5, values
    return {'levels': values.tolist(), 'mean': float(a.mean()),
            'changed_pixels': float(np.count_nonzero(a[1:] != a[:-1], axis=(1, 2)).mean())}


report = {}
if args.engine_log:
    log = args.engine_log.read_text(encoding='utf-8-sig', errors='replace')
    assert f'shaderplatform="{args.shader_platform}"' in log, 'Wrong shader platform: fixture flags do not select SM5/SM6'
    if args.rhi:
        assert f'rhiname="{args.rhi}"' in log, 'Wrong runtime RHI'
    assert any(line.rstrip().endswith(root.name) for line in log.splitlines() if 'REFLECTION_TEMPORAL_OUTPUT:' in line), 'Log belongs to another capture'
    assert 'REFLECTION_TEMPORAL_PASS:' in log, 'Capture did not finish'
    assert 'REFLECTION_TEMPORAL_FAILED' not in log
    assert not re.search(r'LogShaderCompilers: Error:|Fatal error:|Assertion failed:|Ensure condition failed:', log), 'Shader or engine failure in runtime log'
    report['runtime'] = {'shader_platform': args.shader_platform, 'rhi': args.rhi, 'log': str(args.engine_log)}
for mode in ('stateless', 'adaptive', 'stateless-repeat'):
    still = load(mode + '-static', 48)
    moving = load(mode + '-move-stop', 64)
    data = {'static': stats(still), 'moving': stats(moving[:32]),
            'after_stop': stats(moving[32:]), 'late_after_stop': stats(moving[48:]),
            'history_fraction': float((load(mode + '-history', 2) > 180).mean())}
    assert (data['history_fraction'] > .05 if mode == 'adaptive' else data['history_fraction'] < .001), data
    assert load(mode + '-color', 2, True).std() > 2
    if list(root.glob(mode + '-pulse-*.png')):
        data['pulse'] = stats(load(mode + '-pulse', 48))
        step = load(mode + '-step', 36)
        data['step'] = []
        for begin in (12, 24):
            target = np.median(step[begin + 8:begin + 12], axis=0)
            error = (step[begin:begin + 8] != target).mean(axis=(1, 2))
            data['step'].append({'mismatch_fraction': error.tolist(),
                                 'first_sample_below_1_percent': next((i for i, e in enumerate(error) if e < .01), None),
                                 'first_sample_below_0_1_percent': next((i for i, e in enumerate(error) if e < .001), None)})
        assert np.abs(step[8:12].astype(float).mean(0) - step[20:24].mean(0)).mean() > 1, 'Light step must exercise band changes'
    report[mode] = data

for name, count in [('algorithm-recovered', 2), ('recovered', 2), ('exposure-history', 2), ('tsr-history', 2)]:
    report[name] = float((load(name, count) > 180).mean())
    assert report[name] > .05, (name, report[name])
for name in ('native-history', 'algorithm-reset', 'cut-accepted'):
    report[name] = float((load(name, 1) > 180).mean())
    assert report[name] < .001, (name, report[name])
report['native_error_255'] = float(np.abs(load('native-color', 1, True).astype(float) - load('native-raw', 1, True)).mean())
assert report['native_error_255'] < 3
assert abs(report['adaptive']['static']['mean'] - report['stateless']['static']['mean']) < 10, 'No broad palette collapse'
report['static_change_ratio'] = report['adaptive']['static']['changed_pixels'] / max(1, min(report['stateless']['static']['changed_pixels'], report['stateless-repeat']['static']['changed_pixels']))
report['stateless_bracket_mean_difference'] = abs(report['stateless']['static']['mean'] - report['stateless-repeat']['static']['mean'])
(root / 'adaptive-verification.json').write_text(json.dumps(report, indent=2), encoding='utf-8')
print(json.dumps(report, indent=2))
assert report['static_change_ratio'] < 1, 'Adaptive algorithm must improve both static stateless brackets'
assert report['stateless_bracket_mean_difference'] < 1, 'Native input changed too much between stateless brackets; prime scene before comparison'
if 'step' in report['adaptive']:
    assert all(s['first_sample_below_0_1_percent'] is not None and s['first_sample_below_0_1_percent'] <= 2
               for s in report['adaptive']['step']), 'Both bright and dark steps must settle within three captured observations'
print('REFLECTION_ADAPTIVE_IMAGES_PASS')
