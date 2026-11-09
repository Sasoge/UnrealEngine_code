"""Validate real decal opacity/receiver state and additive reflection recomposition."""
import argparse
from pathlib import Path
import numpy as np
from PIL import Image


def check(root):
    def read(name):
        return np.asarray(Image.open(root / (name + '.png')).convert('RGB'), dtype=float)

    def interior(mask):
        result = mask.copy()
        for axis in (0, 1):
            for offset in (-3, -2, -1, 1, 2, 3):
                result &= np.roll(mask, offset, axis)
        result[:4] = result[-4:] = False
        result[:, :4] = result[:, -4:] = False
        return result

    shape = read('decal-shape')[:, :, 0]
    box = interior(read('decal-box')[:, :, 0] > 250)
    opaque = interior(shape > 250)
    partial = interior((shape > 85) & (shape < 94))
    holes = box & interior(shape < 2)
    ground = interior(read('mesh-only')[:, :, 0] > 250)
    assert opaque.sum() > 200, ('Missing opaque decal coverage', opaque.sum())
    assert partial.sum() > 200, ('Missing fractional coverage', partial.sum())
    assert holes.sum() > 200, ('Box/opacity holes are not distinguished', holes.sum())
    assert ground.sum() > box.sum(), 'Mesh/decal union reference is invalid'
    for name in ('untagged', 'actor-tag-only', 'decal-untagged-again', 'decal-zero-opacity', 'decal-hidden',
                 'receiver-disabled', 'out-of-projection', 'final-removed-tag'):
        assert (read(name)[ground] < 2).all(), name

    results = {}

    def near(a, b, name, pixels=ground, tolerance=2):
        error = float(np.abs(a[pixels] - b[pixels]).mean())
        assert error < tolerance, (name, error)
        results[name] = round(error, 4)

    near(read('decal-half-opacity'), read('decal-shape') * .5, 'Half opacity', box)
    for name in ('decal-mid', 'decal-retagged', 'decal-overlap', 'decal-overlap-removed'):
        near(read(name), read('decal-shape'), name, tolerance=.1)
    near(read('decal-restored'), read('decal-shape'), 'Projection/visibility restoration', tolerance=.1)
    near(read('mesh-plus-decal'), read('mesh-only'), 'Mesh and decal union', tolerance=.1)
    near(read('raw-tagged'), read('raw-untagged'), 'Native reflection unchanged', tolerance=3)
    near(read('none-filtered'), read('zero-reference'), 'No leakage through residual')

    for prefix in ('', 'other-zero-'):
        full = read(prefix + 'full' if prefix else 'full-reference')
        zero = read(prefix + 'reference' if prefix else 'zero-reference')
        filtered = read(prefix + 'filtered' if prefix else 'decal-filtered')
        # Exclude display clipping: the compositing operation is linear HDR, screenshot is LDR.
        usable = ground & (full < 246).all(axis=2) & (zero < 246).all(axis=2)
        expected = zero + (full - zero) * (shape[:, :, None] / 255)
        near(filtered, expected, prefix + 'Coverage composition', usable, tolerance=3)
        near(filtered, full, prefix + 'Opaque interior', usable & opaque, tolerance=3)
        near(filtered, zero, prefix + 'Transparent holes', usable & holes, tolerance=3)
        assert (full[usable & opaque] - zero[usable & opaque]).mean() > 2, 'Insufficient reflection input'
        assert (usable & partial).sum() > 100

    near(read('ao-tagged'), read('ao-untagged'), 'Material AO preserved', tolerance=.1)
    near(read('emissive-tagged'), read('emissive-untagged'), 'Emission preserved', tolerance=.1)
    print(f'{root.name}: PASS; opaque={opaque.sum()}, partial={partial.sum()}, holes={holes.sum()}; MAE /255: {results}')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('root', type=Path)
    check(parser.parse_args().root)
