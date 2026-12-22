"""Verify -ToonGrilleTest in Level_Day_Kogecha at 1390x1140. Optional second argument: -ToonFarTiming CSV."""
import sys
from pathlib import Path

import cv2
import numpy as np

from check_far_structure import timing


def frame(folder, label, i=0):
    path = folder / f'{label}-{i:03}.png'
    image = cv2.imread(str(path))
    if image is None or image.shape != (1140, 1390, 3):
        raise ValueError(f'Invalid capture {path}')
    return image.astype(np.float32)


def roi(image):
    return image[570:590, 706:722]


def measure(folder, label, count):
    crops = []
    for i in range(count):
        image = frame(folder, label, i)
        if label.startswith('pan'):
            # At the opening center, -3.5 cm per frame projects to
            # -11.62, -0.67 pixels over 31 intervals in this view.
            center = (713.5 - i*11.62/31, 579.5 - i*0.67/31)
            crop = cv2.getRectSubPix(image, (16, 20), center)
        else:
            crop = roi(image)
        crops.append(crop.mean(axis=2))
    delta = np.abs(np.diff(crops, axis=0))
    mean = delta.mean()
    jumps = (delta > 20).sum(axis=(1, 2)).mean()
    print(f'{label:8} adjacent MAE {mean:6.3f}   pixels above 20 per interval {jumps:6.2f}')
    return mean, jumps


def preview(folder, label):
    b, g, r = cv2.split(roi(frame(folder, label)))
    return np.mean((g > 160) & (g-b > 8) & (g-r > 80))


def inspect(folder):
    for label, count in [('s92_', 30), ('s83_', 30), ('s100_', 16), ('s67_', 16),
                         ('low', 16), ('taa', 16), ('mid', 16), ('pan', 32)]:
        off, on = [measure(folder, label + mode, count) for mode in '01']
        if label in ('s92_', 's83_') and (off[1] < 10 or on[1] > 0.1*off[1] or on[0] >= off[0]):
            raise ValueError(f'{label} did not reproduce and suppress grille shimmer')
    visible, blocked = [preview(folder, name) for name in ('mask', 'cover2')]
    near = np.abs(frame(folder, 'near0') - frame(folder, 'near1'))[475:680, 602:825].mean()
    cover = np.abs(roi(frame(folder, 'cover0')) - roi(frame(folder, 'cover1'))).mean()
    print(f'preview visible {visible:.3f} blocked {blocked:.3f} near MAE {near:.3f} cover MAE {cover:.3f}')
    if visible < 0.5 or blocked > 0.05 or near > 3 or cover > 3:
        raise ValueError('Check coverage, foreground rejection or near-view detail')
    print('GRILLE_CHECK_PASS')


if __name__ == '__main__':
    inspect(Path(sys.argv[1]))
    if len(sys.argv) > 2:
        timing(Path(sys.argv[2]))
