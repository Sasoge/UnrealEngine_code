"""Check receiver filtering and preservation of signed material AO/emission metadata."""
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
            for distance in (-3, -2, -1, 1, 2, 3):
                result &= np.roll(mask, distance, axis=axis)
        result[:4] = result[-4:] = False
        result[:, :4] = result[:, -4:] = False
        return result

    mask = interior((read('floor-tags') > 250).all(axis=2))
    assert mask.sum() > 5000, ('Missing component tags', mask.sum())
    for name in ('no-tags', 'actor-tags-only', 'removed-tags'):
        assert (read(name)[mask] < 2).all(), name

    errors = {}

    def near(a, b, label, pixels=mask, tolerance=2):
        error = np.abs(a[pixels] - b[pixels]).mean()
        assert error < tolerance, (label, error)
        errors[label] = round(float(error), 4)

    near(read('filtered-tagged'), read('full-tagged'), 'Tagged surfaces retained')
    near(read('filtered-none'), read('zero-reference'), 'No reflection leaking through Other=1')
    near(read('full-untagged'), read('full-tagged'), 'Default-off parity')
    near(read('raw-untagged'), read('raw-tagged'), 'Raw reflection source unchanged', tolerance=3)
    near(read('other-zero-filtered'), read('other-zero-full'), 'Independent of Other=0')
    near(read('other-zero-none'), read('other-zero-reference'), 'No tags Other=0')
    assert (read('full-tagged')[mask] - read('zero-reference')[mask]).mean() > 2, 'No useful reflection input'
    if 'Lumen' in root.name:
        raw = read('raw-tagged')[mask]
        assert ((raw[:, 0] > 150) & (raw[:, 1] < 60)).sum() > 20, 'Untagged red object missing from reflection'
        assert ((raw[:, 1] > 150) & (raw[:, 0] < 60)).sum() > 20, 'Untagged green object missing from reflection'
    near(read('metadata-ao-tagged'), read('metadata-ao-untagged'), 'AO sign preservation', tolerance=.1)
    assert np.abs(read('metadata-ao-tagged')[mask] - 64).mean() < 2
    assert (read('metadata-valid-tagged')[mask] > 250).all()
    near(read('metadata-emission-tagged'), read('metadata-emission-untagged'), 'Emission preservation', tolerance=.1)
    assert read('metadata-emission-tagged')[mask].mean() > 5
    near(read('metadata-output-tagged'), read('metadata-output-untagged'), 'AO and emission composition preservation', tolerance=3)

    if (root / 'nanite-tag.png').exists():
        nanite = interior((read('nanite-tag') > 250).all(axis=2))
        assert nanite.sum() > 500, 'Nanite flag missing'
        assert (read('nanite-remove-tag')[nanite] < 2).all()
        assert np.abs(read('nanite-ao')[nanite] - 64).mean() < 2
        assert read('nanite-emission')[nanite].mean() > 5
    print(f'{root.name}: PASS; receiver pixels={mask.sum()}; MAE /255: {errors}')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('root', type=Path)
    check(parser.parse_args().root)
