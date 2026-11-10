"""Quantify five-band stability and settling from real ordinary PIE frames.

Reports both legacy brackets. Movement includes real image changes; only the
stationary tail is a flicker metric. No claim about reflected-hit reprojection.
"""
from pathlib import Path
import json
import sys
import cv2
import numpy as np

root = Path(sys.argv[1])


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
for mode in ('legacy', 'adaptive', 'legacy-repeat'):
    still = load(mode + '-static', 48)
    moving = load(mode + '-move-stop', 64)
    data = {'static': stats(still), 'moving': stats(moving[:32]),
            'after_stop': stats(moving[32:]), 'late_after_stop': stats(moving[48:]),
            'history_fraction': float((load(mode + '-history', 2) > 180).mean())}
    assert data['history_fraction'] > .05, data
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
assert abs(report['adaptive']['static']['mean'] - report['legacy']['static']['mean']) < 10, 'No broad palette collapse'
report['static_change_ratio'] = report['adaptive']['static']['changed_pixels'] / max(1, min(report['legacy']['static']['changed_pixels'], report['legacy-repeat']['static']['changed_pixels']))
report['legacy_bracket_mean_difference'] = abs(report['legacy']['static']['mean'] - report['legacy-repeat']['static']['mean'])
(root / 'adaptive-verification.json').write_text(json.dumps(report, indent=2), encoding='utf-8')
print(json.dumps(report, indent=2))
assert report['static_change_ratio'] < 1, 'Adaptive algorithm must improve both static legacy brackets'
assert report['legacy_bracket_mean_difference'] < 1, 'Native input changed too much between legacy brackets; prime scene before comparison'
if 'step' in report['adaptive']:
    assert all(s['first_sample_below_0_1_percent'] is not None and s['first_sample_below_0_1_percent'] <= 2
               for s in report['adaptive']['step']), 'Both bright and dark steps must settle within three captured observations'
print('REFLECTION_ADAPTIVE_IMAGES_PASS')
