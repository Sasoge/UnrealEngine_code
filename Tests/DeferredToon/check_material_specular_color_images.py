"""Check GPU screenshots from verify_material_specular_color_editor.py."""
import sys
from pathlib import Path
import numpy as np
from PIL import Image

root = Path(sys.argv[1]) if len(sys.argv) > 1 else Path('Project/test/Saved/Automation/MaterialSpecularColor')


def read(name):
    return np.asarray(Image.open(root / (name + '.png')).convert('RGB'))


valid = read('red-valid')
coverage = valid[:, :, 0] > 250
assert coverage.sum() > 1000, 'Fixture needs visible authored material pixels'
for name in ['absent-color', 'absent-valid', 'black-color', 'absent-after-colored']:
    assert read(name).max() <= 1, name + ' should be zero'
for name in ['black-valid', 'default-white']:
    assert np.array_equal(valid, read(name)), name + ' lost authored coverage'
for name, expected in [('red-color', [255, 0, 0]), ('green-color', [0, 255, 0]),
                       ('clamped-color', [255, 0, 64]), ('color-light-independent', [255, 0, 0])]:
    error = np.abs(read(name)[coverage].astype(float) - expected)
    assert np.quantile(error, .99) <= 2, (name, np.quantile(error, .99))
for name, changed in [('mixed-instances', [0, 0, 255]), ('instance-updated', [0, 255, 0])]:
    pixels = read(name).astype(int)
    for expected in [[255, 0, 0], changed]:
        assert (np.max(np.abs(pixels - expected), axis=2) < 3).sum() > 100, (name, expected)
masked_count = (read('masked-valid')[:, :, 0] > 250).sum()
solid_sphere = read('solid-sphere-valid')[:, :, 0] > 250
assert 100 < masked_count < solid_sphere.sum() * .95, ('Masked sphere coverage', masked_count, solid_sphere.sum())
assert read('foreground-unset')[solid_sphere].max() <= 1, 'Unpainted foreground inherited background color'
native = read('native-without-node').astype(int)
control_error = np.abs(native - read('native-repeat').astype(int))
node_error = np.abs(native - read('native-with-node').astype(int))
# Native rendering has a small frame-varying residual even with shadows disabled.
# Measure that unchanged-material control rather than treating every pixel as static.
assert control_error.max() <= 8 and control_error.mean() < .05, 'Native control is too noisy for this comparison'
assert node_error.max() <= max(2, control_error.max() + 1), 'Node exceeded native control peak error'
assert node_error.mean() <= control_error.mean() + .001, 'Node introduced a systematic native color change'
bands = read('bands-with-node')
assert np.unique(bands[:, :, 0]).size > 1, 'Highlight comparison needs nonempty selection'
assert np.array_equal(bands, read('bands-without-node')), 'Node changed highlight selection'
print('Native control / node error (RGB max, mean):', (control_error.max(), control_error.mean()), (node_error.max(), node_error.mean()))
print('MATERIAL_SPECULAR_COLOR_PASS: constants, absent/black, default, clamp, instances, masked, native shading and bands')
