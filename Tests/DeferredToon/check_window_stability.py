"""Check -ToonWindowStabilityTest screenshots and optional -ToonFarTiming CSV."""
import sys
from pathlib import Path

import cv2
import numpy as np

from check_far_structure import timing


def frames(folder, name, count):
    result = []
    for i in range(count):
        path = folder / f'{name}-{i:03}.png'
        image = cv2.imread(str(path), cv2.IMREAD_GRAYSCALE)
        if image is None or image.shape != (694, 970):
            raise ValueError(f'Invalid capture {path}')
        result.append(image)
    return np.stack(result)


def measure(images, rect, moving):
    x, y, right, bottom = rect
    # Approximate registration of the rear facade at 74 m. Do not interpret
    # the residual during motion as flicker alone (parallax, occlusion).
    step = 3 * 485 / np.tan(np.deg2rad(100.745 / 2)) / 7400 if moving else 0
    samples = []
    for i, image in enumerate(images):
        offset = x - step * i
        start = int(np.floor(offset))
        region = image[y:bottom, start:start + right - x + 1].astype(np.float32)
        samples.append(region[:, :-1] + (offset - start) * np.diff(region, axis=1))
    luma = np.stack(samples)
    delta = np.abs(np.diff(luma, axis=0))
    return np.array([(delta > 20).sum() / len(delta), delta.mean(), (luma < 45).sum() / len(luma)])


def inspect(folder):
    regions = {'rear': (440, 363, 688, 462), 'strip': (604, 423, 642, 441),
               'small': (555, 368, 600, 438), 'near': (164, 571, 270, 599)}
    print('Mean jump count (>20/255), mean absolute difference, dark pixel count (<45)')
    for scale, aa in [(100, 4), (67, 4), (100, 2)]:
        for moving in (False, True):
            modes = range(5) if (scale, aa, moving) == (100, 4, False) else (0, 4)
            stats = {}
            for mode in modes:
                name = f'{"p" if moving else "w"}{scale}_{aa}_{mode}'
                seq = frames(folder, name, 40 if moving else 32)
                stats[mode] = {k: measure(seq, rect, moving) for k, rect in regions.items()
                               if not moving or k != 'near'}
                print(name, *(f'{k} {v[0]:.2f}/{v[1]:.3f}/{v[2]:.0f}' for k, v in stats[mode].items()))
            old, new = stats[0], stats[4]
            if aa == 4:
                for k in ('rear', 'strip', 'small'):
                    if old[k][0] < 3 or new[k][0] >= .80 * old[k][0]:
                        raise ValueError(f'{name}: check framing and jump count for {k}')
            if new['rear'][1] > old['rear'][1] * 1.1 + .05:
                raise ValueError(f'{name}: increased temporal variation')
            ink = new['rear'][2]
            if not .85 * old['rear'][2] < ink < 1.15 * old['rear'][2]:
                raise ValueError(f'{name}: large change in dark-pixel coverage')
            if not moving and abs(new['near'][1] - old['near'][1]) > .25:
                raise ValueError(f'{name}: near-field control changed')

    # The center of the blocker is well inside the right-hand strip.
    def center(name, count):
        return frames(folder, name, count)[:, 425:434, 610:636].astype(np.float32)

    front = [center(f'cover{m}', 8).mean(axis=0) for m in (0, 4)]
    front_diff = np.abs(front[0] - front[1]).mean()
    print('foreground MAE', front_diff)
    if front_diff > 2:
        raise ValueError('Window shading crossed the foreground blocker')
    for m in (0, 4):
        expected = center(f'w100_4_{m}', 32).mean(axis=0)
        blocked = np.abs(expected - front[m // 4]).mean()
        errors = np.abs(center(f'reveal{m}', 16) - expected).mean(axis=(1, 2))
        print('cover MAE, reveal errors', m, blocked, np.round(errors, 2))
        if blocked < 15 or errors[-4:].mean() > .25 * blocked:
            raise ValueError('Ineffective occluder or persistent disocclusion trail')
    print('WINDOW_STABILITY_CHECK_PASS')


if __name__ == '__main__':
    inspect(Path(sys.argv[1]))
    if len(sys.argv) > 2:
        print('Timing groups 0 / 1 correspond to WindowStability 0 / 4')
        timing(Path(sys.argv[2]))
