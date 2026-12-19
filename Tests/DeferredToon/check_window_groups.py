"""Check -ToonWindowTest or -ToonWindowSketchTest captures, optionally with the timing CSV."""
import sys
from pathlib import Path

import numpy as np

from check_far_structure import frame, sequence, timing


def accepted(image):
    # Restrict to the four balcony openings. The sky has a similar hue.
    b, g, r = image[282:480, 488:555].astype(np.float32).transpose(2, 0, 1)
    return np.count_nonzero((g > 160) & (g - b > 8) & (g - r > 80))


def inspect(folder):
    for aa in ('tsr', 'taa'):
        for moving in (False, True):
            for mode in '01':
                sequence(folder, aa + ('pan' if moving else '') + mode, moving)
    sketch = (folder / 'match100-000.png').exists()
    poses = ['match', 'north', 'full', 'street']
    if sketch:
        poses += ['ref', 'saved']
    for pose in poses:
        if sketch:
            levels = (0, 50, 100) if pose == 'saved' else (0, 25, 50, 75, 100)
            steps = [frame(folder, pose + str(i)) for i in levels]
            if any(np.array_equal(a, b) for a, b in zip(steps, steps[1:])):
                raise ValueError(f'Missing sketch step in {pose}')
            old, new = steps[0], steps[-1]
        else:
            old, new, preview = [frame(folder, pose + str(i)) for i in range(3)]
            if not np.any(np.abs(preview.astype(float) - new) > 50):
                raise ValueError(f'Missing window diagnostic in {pose}')
        delta = np.abs(new.astype(float) - old)
        if not np.any(delta > 15):
            raise ValueError(f'No window comparison in {pose}')
        if pose == 'match':
            if sketch:
                roi = np.s_[282:480, 488:555]
                changed = delta[roi].mean()
                repeat = np.abs(frame(folder, 'return')[roi].astype(float) - new[roi]).mean()
                print('four windows MAE change/return', changed, repeat)
                if changed < 1 or repeat >= changed * 0.5:
                    raise ValueError('Window drawing changed after returning to the same pose')
            for box in (delta[500:770, :220], delta[300:735, 935:1200]):
                print('foreground MAE', box.mean())
                if box.mean() > 1:
                    raise ValueError('Unexpected foreground changes')
    count = accepted(frame(folder, 'match2'))
    forced = accepted(frame(folder, 'force'))
    if min(count, forced) < 100:
        raise ValueError('Missing window diagnostic')
    for name in ('near', 'mid', 'silhouette', 'original', 'off'):
        pixels = accepted(frame(folder, name))
        print('diagnostic pixels', name, pixels)
        if pixels > count * 0.05:
            raise ValueError(f'Window treatment leaked into {name}')
    print('diagnostic pixels automatic/forced far', count, forced)
    print('WINDOW_CAPTURE_CHECK_PASS')


if __name__ == '__main__':
    inspect(Path(sys.argv[1]))
    if len(sys.argv) > 2:
        timing(Path(sys.argv[2]))
