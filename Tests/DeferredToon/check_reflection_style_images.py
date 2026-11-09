"""Check real GPU images for bypass, discrete bands, hue, exposure and composition."""
import argparse
from pathlib import Path
import numpy as np
from PIL import Image


def check(root):
    def image(name):
        return np.asarray(Image.open(root / (name + '.png')).convert('RGB'), dtype=float) / 255

    def interior(mask, radius=4):
        result = mask.copy()
        for axis in (0, 1):
            for offset in range(-radius, radius + 1):
                result &= np.roll(mask, offset, axis=axis)
        result[:radius] = result[-radius:] = False
        result[:, :radius] = result[:, -radius:] = False
        return result

    mask = interior((image('tag-mask') > .99).all(axis=2))
    assert mask.sum() > 5000, 'No reflection receiver fixture'
    errors = {}
    tolerance = 3 / 255 if 'Lumen' in root.name else 1 / 255

    def near(a, b, label, pixels=mask, limit=tolerance):
        error = float(np.abs(a[pixels] - b[pixels]).mean())
        errors[label] = round(error * 255, 5)
        assert error <= limit, (label, error * 255)

    raw = image('raw')
    near(raw, image('native-preview'), 'Native preview parity')
    near(image('native-output'), image('native-ignored-settings'), 'Native skips all style settings')
    near(image('native-output'), image('native-restored'), 'Native restoration')
    near(raw, image('raw-styled'), 'Original reflection export unchanged')
    near(image('disabled-native'), image('disabled-style'), 'Override disabled bypass')
    near(image('diffuse-native'), image('diffuse-style'), 'Indirect diffuse unchanged')
    near(image('zero'), image('no-tags'), 'Untagged receivers have no reflection')
    near(image('full'), image('tagged'), 'Tagged receiver retains output')
    assert np.abs(image('full')[mask] - image('zero')[mask]).mean() > .003, 'No measurable reflection output'
    near(image('half'), (image('full') + image('zero')) * .5, 'Intensity applied after styling', limit=3 / 255)

    for name, count in [('hard-bands', 4), ('six-bands', 6), ('filtered-bands', 4)]:
        values = image(name)[mask, 0]
        distance = np.min(np.abs(values[:, None] - np.linspace(0, 1, count)), axis=1)
        # The preview passes through the scene-color format and an 8-bit screenshot.
        # R11G11B10 can encode 0.6 as 0.59375 (151/255), without adding a new band.
        assert np.quantile(distance, .99) < 3 / 255, (name, 'Non-discrete band values')
        assert np.unique(np.rint(values * 255)).size <= count, (name, 'Unexpected intermediate colors')
        assert np.unique(np.rint(values * (count - 1))).size >= 2, (name, 'Insufficient band coverage')

    styled = image('hard-preview')
    useful = mask & (raw.max(axis=2) < .95) & (styled.max(axis=2) < .95)
    useful &= (styled.max(axis=2) > .05) & (raw.max(axis=2) > .05)
    assert useful.sum() > 500, 'Insufficient unclipped hue samples'
    native_chroma = raw / np.maximum(raw.sum(axis=2, keepdims=True), 1e-6)
    styled_chroma = styled / np.maximum(styled.sum(axis=2, keepdims=True), 1e-6)
    near(native_chroma, styled_chroma, 'RGB ratio preservation', pixels=useful, limit=3 / 255)
    # Display conversion must cancel pre-exposure while thresholds stay scene-linear.
    near(image('raw'), image('raw-exposure'), 'Raw exposure fixture', limit=4 / 255)
    near(styled, image('hard-exposure'), 'Styled pre-exposure invariance', limit=4 / 255)
    near(image('hard-bands'), image('band-exposure'), 'Band pre-exposure invariance', limit=4 / 255)
    near(image('hard-bands'), image('bands-intensity-zero'), 'Intensity does not change selection', limit=3 / 255)
    print(f'{root.name}: PASS; pixels={int(mask.sum())}; hue samples={int(useful.sum())}; MAE /255={errors}')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('root', type=Path)
    check(parser.parse_args().root)
