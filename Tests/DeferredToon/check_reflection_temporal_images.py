"""Validate ordinary PIE frames from verify_reflection_temporal_editor.py.

Requires numpy/OpenCV. Motion metrics include genuine image motion; they are not
a measurement of noise alone. Static off/on/off bracket and sky pulses isolate
threshold amplification more directly. No HighResShot captures are accepted.
"""
from pathlib import Path
import json
import sys
import cv2
import numpy as np

root = Path(sys.argv[1])
city = 'City' in root.name
sky = 'Sky' in root.name


def frames(name, count, color=False):
    paths = sorted(root.glob(name + '-[0-9]*.png'))
    assert len(paths) == count, (name, len(paths), count)
    a = np.array([cv2.imread(str(p), cv2.IMREAD_COLOR if color else cv2.IMREAD_GRAYSCALE) for p in paths])
    assert a.shape[1:3] == (540, 960), (name, a.shape)
    return a


def bands(name, count):
    a = frames(name, count).astype(np.int16)
    assert 1 < len(np.unique(a)) <= 4, (name, np.unique(a))
    return a, {'mean_band_value': float(a.mean()),
               'mean_changed_pixels': float(np.sum(a[1:] != a[:-1], axis=(1, 2)).mean())}


off, a = bands('static-off', 24)
on, b = bands('static-on', 24)
_, repeat = bands('static-off-repeat', 24)
report = {'static_off': a, 'static_on': b, 'static_off_repeat': repeat}
# Static camera must benefit without merely making the reflection all black.
assert abs(a['mean_band_value'] - b['mean_band_value']) < 10, report
assert b['mean_changed_pixels'] < max(10, min(a['mean_changed_pixels'], repeat['mean_changed_pixels']) * .85), report

for name, count in [('accepted', 2), ('motion-accepted', 8), ('recovered', 2),
                    ('settings-recovered', 2), ('restored', 2), ('exposure-history', 2), ('tsr-history', 2)]:
    report[name] = float((frames(name, count) > 180).mean())
    assert report[name] > (.08 if city else .5), (name, report[name])
for name in ('cut-accepted', 'settings-reset', 'native-history'):
    report[name] = float((frames(name, 1) > 180).mean())
    assert report[name] < .001, (name, report[name])

off_m, a_m = bands('motion-off', 32)
on_m, b_m = bands('motion-on', 32)
report.update(motion_off=a_m, motion_on=b_m)
# Same camera poses; broad guard against newly created large, dark trails.
# One-band differences near boundaries are the intended hysteresis behavior.
report['motion_more_than_one_band_fraction'] = float((np.abs(off_m - on_m) > 90).mean())
assert report['motion_more_than_one_band_fraction'] < .02, report

native = frames('native-color', 1, True).astype(float)
raw = frames('native-raw', 1, True).astype(float)
report['native_bypass_mean_error_255'] = float(np.abs(native - raw).mean())
assert report['native_bypass_mean_error_255'] < 3, report
for name in ('final-native', 'final-stable'):
    assert np.std(frames(name, 1, True)) > 5, name

if sky:
    _, pulse_off = bands('pulse-off', 24)
    _, pulse_on = bands('pulse-on', 24)
    report.update(pulse_off=pulse_off, pulse_on=pulse_on)
    assert pulse_on['mean_changed_pixels'] < pulse_off['mean_changed_pixels'] * .5, report

(root / 'verification.json').write_text(json.dumps(report, indent=2), encoding='utf-8')
print(json.dumps(report, indent=2))
print('REFLECTION_TEMPORAL_IMAGES_PASS')
