"""Check verify_row_lod_editor.py -ToonWindowReturnsTest output and optional timing CSV."""
import sys
from pathlib import Path

import cv2
import numpy as np

from check_far_structure import timing


def inspect(root):
    def read(name, index=0):
        path = root / f'{name}-{index:03}.png'
        image = cv2.imread(str(path))
        if image is None or image.shape != (900, 1400, 3):
            raise ValueError(f'Invalid capture {path}')
        return image

    # Two mirrored facades, four floors and both returns. Stay inside the
    # projected strips so that the rim itself is not penalized for being dark.
    boxes = [(x, y) for x in (530, 618, 778, 864) for y in (330, 395, 459, 523)]

    def strips(image, dx=0):
        return np.stack([image[y:y+14, x-dx:x-dx+5] for x, y in boxes])

    def changes(name, count, moving):
        series = []
        for i in range(count):
            image = cv2.cvtColor(read(name, i), cv2.COLOR_BGR2GRAY).astype(float)
            # Approximate horizontal parallax at the facade depth, in display pixels.
            shift = 3*i * 700 / np.tan(np.deg2rad(34)) / 6150 if moving else 0
            left = int(shift)
            part = shift - left
            series.append((1-part)*strips(image, left) + part*strips(image, left+1))
        diff = np.abs(np.diff(series, axis=0))
        return diff.mean(), (diff > 20).sum() / (count-1)

    bgr = strips(read('mask')).astype(float)
    covered = (bgr[..., 1] - bgr[..., 2] > 40).mean(axis=(1, 2))
    print('return coverage', np.round(covered, 2))
    if covered.min() < .8:
        raise ValueError('Check framing and paired return masks')
    for label, count in [('front', 24), ('pan', 32), ('taa', 8)]:
        old, new = [changes(f'{label}{mode}', count, label == 'pan') for mode in (0, 1)]
        print(label, 'MAE and jumps >20/255 per frame', old, new)
        if label != 'taa' and (new[0] > old[0] * .6 or new[1] > 1):
            raise ValueError(f'TSR return stabilization failed in {label}')
        if new[0] > old[0] * 1.1 + .1:
            raise ValueError(f'Increased return variation in {label}')

    def mean(label, mode, region):
        return np.mean([read(f'{label}{mode}', i)[region] for i in range(6)], axis=0)

    for label, region in [('near', np.s_[180:700, 200:1200]), ('cover', np.s_[330:344, 530:535]),
                          ('front', np.s_[333:345, 558:594])]:
        a, b = [mean(label, mode, region) for mode in (0, 1)]
        error = np.abs(a-b).mean()
        print(label, 'control MAE', error)
        # Disabling the whole window treatment also changes the glass itself.
        if label == 'front':
            if error < 5:
                raise ValueError('Window grouping did not change the glass')
            continue
        if error > 2:
            raise ValueError(f'{label} control changed')
        if label == 'cover' and np.abs(a - mean('front', 0, region)).mean() < 10:
            raise ValueError('Occluder missed the test strip')
    print('WINDOW_RETURNS_CHECK_PASS')


if __name__ == '__main__':
    inspect(Path(sys.argv[1]))
    if len(sys.argv) > 2:
        print('Timing groups 0 / 1 correspond to FarWindows off / on')
        timing(Path(sys.argv[2]))
