"""GPU behavior checks for -reflectiontwotone ordinary PIE captures."""
from pathlib import Path
import json
import sys
import cv2
import numpy as np

root = Path(sys.argv[1])
report = {}


def images(name, count, color=False):
    paths = sorted(root.glob(name + '-[0-9]*.png'))
    assert len(paths) == count, (name, len(paths))
    a = np.array([cv2.imread(str(p), cv2.IMREAD_COLOR if color else cv2.IMREAD_GRAYSCALE) for p in paths])
    assert a.shape[1:3] == (540, 960), (name, a.shape)
    return a[..., ::-1] if color else a


def image(name):
    return images(name, 1, True)[0].astype(float) / 255


def mask(name):
    a = images(name, 1)[0]
    assert set(np.unique(a)) <= {0, 255}, (name, np.unique(a))
    return a > 127


def interior(m):
    return cv2.erode(m.astype(np.uint8), np.ones((5, 5), np.uint8)) > 0


ref = image('reference')
response = image('dark-response')
valid = ref.max(2) > .005
lit, lit_b, lit_stable = mask('mask-a'), mask('mask-b'), mask('mask-a-stable')
assert lit.sum() > 500 and (valid & ~lit).sum() > 500, 'Both classes must be exercised'
report['dark_color_mask_change_fraction'] = float(np.mean(lit != lit_b))
assert report['dark_color_mask_change_fraction'] < .02, report

for suffix, lit_mask, reference in [('', lit, ref), ('-stable', lit_stable, image('reference-stable'))]:
    a = image('color-a' + suffix)
    selected = interior(valid & lit_mask)
    error = float(np.abs(a[selected] - reference[selected]).mean() * 255)
    report['original_lit_rgb_error_255' + suffix] = error
    assert error < 3, (suffix, error)
    selected = interior(valid & ~lit_mask)
    error = float(np.abs(a[selected] - response[selected] * np.array([.03, .05, .08])).mean() * 255)
    report['authored_dark_rgb_error_255' + suffix] = error
    assert error < 1.5, (suffix, error)
selected = interior(valid & ~lit_b)
report['changed_dark_rgb_error_255'] = float(np.abs(image('color-b')[selected] - response[selected] * np.array([.08, .02, .04])).mean() * 255)
assert report['changed_dark_rgb_error_255'] < 1.5, report
selected = interior(lit & lit_b)
assert np.abs(image('color-a')[selected] - image('color-b')[selected]).mean() * 255 < 3

report['lit_fraction_initial'] = float(lit.mean())
report['lit_fraction_raised_threshold'] = float(mask('raised-threshold').mean())
assert report['lit_fraction_raised_threshold'] < report['lit_fraction_initial']
report['exposure_color_error_255'] = float(np.abs(image('color-a') - image('color-exposure')).mean() * 255)
assert report['exposure_color_error_255'] < 3, report
assert np.mean(mask('mask-exposure') != lit) < .02

for name, count in [('static-off', 24), ('static-on', 24), ('static-off-repeat', 24), ('motion-off', 32), ('motion-on', 32)]:
    a = images(name, count)
    assert set(np.unique(a)) <= {0, 255}, name
    report[name] = float(np.sum(a[1:] != a[:-1], axis=(1, 2)).mean())
assert report['static-on'] < max(10, min(report['static-off'], report['static-off-repeat']) * .9), report
for name, count in [('accepted', 2), ('recovered', 2), ('settings-recovered', 2), ('restored', 2), ('tsr-history', 2), ('motion-accepted', 8)]:
    report[name] = float((images(name, count) > 180).mean())
    assert report[name] > .08, (name, report[name])
for name in ('cut-accepted', 'settings-reset', 'native-history'):
    assert (images(name, 1) > 180).mean() < .001, name
assert 1 < len(np.unique(images('legacy-bands', 1))) <= 4

if 'City' not in root.name:
    zero, full = image('composite-zero'), image('composite-full')
    assert np.abs(full - zero).mean() > .005
    report['receiver_gating_error_255'] = float(np.abs(image('composite-no-tags') - zero).mean() * 255)
    assert report['receiver_gating_error_255'] < 3, report
    report['intensity_half_error_255'] = float(np.abs(image('composite-half') - (zero + full) / 2).mean() * 255)
    assert report['intensity_half_error_255'] < 3, report

(root / 'verification.json').write_text(json.dumps(report, indent=2), encoding='utf-8')
print(json.dumps(report, indent=2))
print('REFLECTION_TWOTONE_IMAGES_PASS')
