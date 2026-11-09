"""Validate reflection-source behavior from ordinary PIE frames, not HighResShot."""
import argparse
import json
from pathlib import Path

import numpy as np
from PIL import Image


def check(root):
    def read(name):
        result = np.asarray(Image.open(root / (name + '.png')).convert('RGB'), dtype=float)
        assert result.shape == (540, 960, 3), (name, result.shape)
        return result

    receiver = read('receivers')[:, :, 0] > 250
    assert receiver.sum() > 100000, 'Missing reflection receiving surface'
    native, styled = read('native'), read('styled')
    # Native red/green emissive objects have blue authored main-view replacements.
    # Require a substantial set of their actual reflections to inherit blue.
    markers = receiver & ((native[:, :, 0] > 150) | (native[:, :, 1] > 150))
    inherited = markers & (styled[:, :, 2] > styled[:, :, 0] + 40) & (styled[:, :, 2] > styled[:, :, 1] + 40)
    assert markers.sum() > 3000, 'Fixture does not contain native colored reflections'
    assert inherited.sum() > 2000, ('No meaningful styled screen-hit coverage', inherited.sum())
    assert (markers & ~inherited).sum() > 300, 'Fixture lost native fallback coverage'
    results = {'native_marker_pixels': int(markers.sum()), 'styled_hit_pixels': int(inherited.sum())}

    def near(a, b, key, tolerance=1.5, pixels=receiver):
        error = float(np.abs(read(a) - read(b))[pixels].mean())
        assert error < tolerance, (key, error, tolerance)
        results[key] = round(error, 5)

    for name in ('disabled', 'master-off'):
        near('native', name, name)
    for name in ('styled-steady', 'restored', 'master-restored', 'palette-restored',
                 'preexposure', 'preexposure-restored', 'percentage-100', 'returned', 'cut-recovered', 'other-restored'):
        near('styled', name, name)
    near('styled', 'percentage-70', 'render-scale-70', tolerance=3)
    near('styled', 'tsr-67', 'tsr-67', tolerance=4)
    red = read('palette-changed')[inherited].mean(axis=0)
    blue = styled[inherited].mean(axis=0)
    assert red[0] > red[2] + 40 and red[0] > 100, ('Changed palette not inherited', red)
    assert abs(red[0] - blue[2]) < 10, ('Palette change retained stale/incorrect energy', red, blue)
    results['blue_reflection_rgb'] = blue.round(3).tolist()
    results['red_reflection_rgb'] = red.round(3).tolist()
    near('other-full', 'other-full-steady', 'no-recursive-growth', pixels=inherited)
    near('offscreen-native', 'offscreen-styled', 'native-fallback-without-screen-samples')
    cut_error = float(np.abs(read('camera-cut') - styled)[inherited].mean())
    assert cut_error > 5, ('Camera cut did not reject previous source', cut_error)
    results['camera-cut-change'] = round(cut_error, 5)
    # GI uses a matte floor, not the metallic reflection fixture: require real GI
    # signal before checking that enabling reflection-source publication is neutral.
    gi_signal = float(np.abs(read('gi-native') - read('gi-zero'))[receiver].mean())
    assert gi_signal > 1, ('GI neutrality fixture has no measurable GI', gi_signal)
    results['gi-signal'] = round(gi_signal, 5)
    for name in ('gi-styled', 'gi-styled-steady', 'gi-restored'):
        near('gi-native', name, name)
    results['motion_image_mean'] = round(float(read('moved').mean()), 4)
    return results


if __name__ == '__main__':
    parser = argparse.ArgumentParser()
    parser.add_argument('root', type=Path)
    args = parser.parse_args()
    result = check(args.root)
    (args.root / 'validation.json').write_text(json.dumps(result, indent=2), encoding='utf-8')
    print(json.dumps(result, indent=2))
