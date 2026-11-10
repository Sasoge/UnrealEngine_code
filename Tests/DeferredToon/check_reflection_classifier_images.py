"""Verify binary classification ignores receiver Fresnel/F0 in a constant sky."""
import json
from pathlib import Path
import sys
import cv2
import numpy as np

root = Path(sys.argv[1])
report = {}


def frame(name):
    a = cv2.imread(str(root / (name + '-000.png')))
    assert a is not None, name
    assert a.shape == (540, 960, 3), (name, a.shape)
    # Below the horizon in both camera poses; no silhouettes in this fixture.
    return a[240:500, 160:800, ::-1].astype(float) / 255


for name in ('shallow-mask', 'steep-mask', 'high-f0-mask', 'stable-mask', 'exposure-mask'):
    report[name] = float((frame(name) > .99).all(2).mean())
    assert report[name] > .995, (name, report[name])
assert (frame('dark-mask') < .01).all(2).mean() > .995

shallow, steep, high_f0 = [frame(name + '-raw') for name in ('shallow', 'steep', 'high-f0')]
report['raw_shallow_mean'] = float(shallow.mean())
report['raw_steep_mean'] = float(steep.mean())
report['raw_high_f0_mean'] = float(high_f0.mean())
assert abs(shallow.mean() - steep.mean()) > .02, 'Fixture must exercise view-dependent reflection strength'
assert high_f0.mean() > steep.mean() * 1.7, 'Fixture must exercise F0'
for name, raw in [('shallow', shallow), ('steep', steep)]:
    report[name + '_lit_original_error_255'] = float(np.abs(frame(name + '-lit') - raw).mean() * 255)
    assert report[name + '_lit_original_error_255'] < 1.5

response = frame('dark-white')
expected = response * np.array([.1, .2, .3])
for name in ('dark-color', 'dark-stable', 'exposure-dark'):
    report[name + '_error_255'] = float(np.abs(frame(name) - expected).mean() * 255)
    assert report[name + '_error_255'] < 1.5, report
assert response.mean() < .2, 'Dark output must retain receiver response, not paint a fixed solid overlay'
for prefix in ('clearcoat', 'native'):
    report[prefix + '_preservation_error_255'] = float(np.abs(frame(prefix + '-styled') - frame(prefix + '-raw')).mean() * 255)
    assert report[prefix + '_preservation_error_255'] < 1.5

# Compare the old final-luminance classification to the corrected all-lit mask.
for name, raw in [('shallow', shallow), ('steep', steep)]:
    y = raw @ np.array([.2126, .7152, .0722])
    report[name + '_old_false_dark_fraction_at_025'] = float((y < .25).mean())

(root / 'verification.json').write_text(json.dumps(report, indent=2), encoding='utf-8')
print(json.dumps(report, indent=2))
print('REFLECTION_CLASSIFIER_IMAGES_PASS')
