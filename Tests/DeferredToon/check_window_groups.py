"""Check the window grouping, sketch, frame ink or glass ink captures and optional GPU times."""
import sys
from pathlib import Path

import numpy as np

from check_far_structure import frame, sequence, timing


def accepted(image):
    # Restrict to the four balcony openings. The sky has a similar hue.
    b, g, r = image[282:480, 488:555].astype(np.float32).transpose(2, 0, 1)
    return np.count_nonzero((g > 160) & (g - b > 8) & (g - r > 80))


def check_sketch_off(folder, prefix):
    roi = np.s_[282:480, 488:555]
    square = [frame(folder, prefix + mode)[roi].astype(float) for mode in '01']
    drift = np.abs(square[0] - square[1]).mean()
    print('sketch off MAE', drift)
    if drift > 1.0:
        raise ValueError('Sketch ink affected the regular window mode')


def check_glass_ink(folder):
    # These rectangles are inset from the rims in the backlit match camera.
    # Check each pane separately. A darkened frame alone must not pass.
    for aa in ('tsr', 'taa'):
        old, new = (frame(folder, aa + mode).mean(axis=2) for mode in '01')
        delta = old - new
        counts = [int((delta[y+3:y+32, 492:550] > 12).sum()) for y in (287, 338, 388, 439)]
        print(aa, 'darkened glass pixels by window', counts)
        if min(counts) < 10:
            raise ValueError(f'Missing interior shade ink in {aa}')
        # The lower, flat glass should retain its fill color.
        flat = np.stack([delta[y+23:y+30, 505:538] for y in (287, 338, 388, 439)])
        print(aa, 'flat glass MAE', np.abs(flat).mean())
        if np.abs(flat).mean() > 1.0:
            raise ValueError(f'Glass ink changed the flat fill in {aa}')
    check_sketch_off(folder, 'glassSquare')


def check_window_ink(folder):
    # At the backlit street camera only, the four blue panes and surrounding
    # wall are brighter than 46. Dark pixels proxy strong strokes, not raw ink.
    roi = np.s_[282:480, 488:555]
    for aa in ('tsr', 'taa'):
        panes = [frame(folder, aa + mode)[roi].astype(float) for mode in '01']
        delta = np.abs(panes[1] - panes[0]).mean()
        print(aa, 'window stroke change MAE', delta)
        if delta < 0.8:
            raise ValueError(f'Missing stroke changes in {aa}')
    dark = []
    for mode in ('0', '100'):
        rgb = frame(folder, 'match' + mode).mean(axis=2)
        dark.append([int((rgb[y-4:y+42, 485:558] < 46).sum()) for y in (287, 338, 388, 439)])
    print('strong dark pixels by window', dark)
    if not all(0 < new < old for old, new in zip(*dark)):
        raise ValueError('Expected a visible but reduced rim at each opening')
    check_sketch_off(folder, 'square')


def inspect(folder):
    for aa in ('tsr', 'taa'):
        for moving in (False, True):
            for mode in '01':
                sequence(folder, aa + ('pan' if moving else '') + mode, moving)
    sketch = (folder / 'match100-000.png').exists()
    if (folder / 'glassSquare0-000.png').exists():
        check_glass_ink(folder)
    elif (folder / 'square0-000.png').exists():
        check_window_ink(folder)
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
