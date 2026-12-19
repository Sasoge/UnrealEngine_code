"""Run on verify_row_lod_editor.py -ToonWindowTest output, optionally with the timing CSV."""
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
    for pose in ('match', 'north', 'full', 'street'):
        old, new, preview = [frame(folder, pose + str(i)) for i in range(3)]
        delta = np.abs(new.astype(float) - old)
        if not (np.any(delta > 15) and np.any(np.abs(preview.astype(float) - new) > 50)):
            raise ValueError(f'No window comparison in {pose}')
        if pose == 'match':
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
