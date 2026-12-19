"""Check the window grouping, sketch, frame ink, glass ink or far color captures and optional GPU times."""
import sys
from pathlib import Path

import numpy as np

from check_far_structure import frame, sequence, timing


# Pixel coordinates of the four registered openings in the fixed match camera.
WINDOW_ROI = np.s_[282:480, 488:555]
WINDOW_TOPS = (287, 338, 388, 439)


def accepted(image):
    # Restrict to the four balcony openings. The sky has a similar hue.
    b, g, r = image[WINDOW_ROI].astype(np.float32).transpose(2, 0, 1)
    return np.count_nonzero((g > 160) & (g - b > 8) & (g - r > 80))


def check_sketch_off(folder, prefix):
    square = [frame(folder, prefix + mode)[WINDOW_ROI].astype(float) for mode in '01']
    drift = np.abs(square[0] - square[1]).mean()
    print('sketch off MAE', drift)
    if drift > 1.0:
        raise ValueError('Sketch ink affected the regular window mode')


def check_window_contours(folder):
    # At the backlit camera, each sill must be darker than the glass above
    # AND the wall below. A simple color step without a stroke cannot pass.
    image = frame(folder, 'match100').mean(axis=2)
    columns = []
    for y in WINDOW_TOPS:
        inside = image[y+23:y+29, 493:548].mean(axis=0)
        outside = image[y+41:y+45, 493:548].mean(axis=0)
        sill = image[y+31:y+40, 493:548].min(axis=0)
        columns.append(int((np.minimum(inside, outside) - sill > 10).sum()))
    print('sill columns with visible ink out of 55', columns)
    if min(columns) < 44:
        raise ValueError('Missing continuous glass / wall contour')
    # The same street with grouping disabled exercises the ordinary far
    # contour shader. Check the doorway and the roof return, away from glass.
    a, b = [frame(folder, 'ungrouped' + mode).mean(axis=2) for mode in '01']
    delta = a - b
    lower = np.count_nonzero(delta[482:538, 380:630] > 12)
    upper = np.count_nonzero(delta[245:339, 557:663] > 12)
    print('additional ungrouped ink pixels, lower/upper facade', lower, upper)
    if min(lower, upper) < 8:
        raise ValueError('Missing non-window far color contours')


def check_glass_ink(folder):
    # These rectangles are inset from the rims in the backlit match camera.
    # Check each pane separately. A darkened frame alone must not pass.
    for aa in ('tsr', 'taa'):
        old, new = (frame(folder, aa + mode).mean(axis=2) for mode in '01')
        delta = old - new
        counts = [int((delta[y+3:y+32, 492:550] > 12).sum()) for y in WINDOW_TOPS]
        print(aa, 'darkened glass pixels by window', counts)
        if min(counts) < 10:
            raise ValueError(f'Missing interior shade ink in {aa}')
        # The lower, flat glass should retain its fill color.
        flat = np.stack([delta[y+23:y+30, 505:538] for y in WINDOW_TOPS])
        print(aa, 'flat glass MAE', np.abs(flat).mean())
        if np.abs(flat).mean() > 1.0:
            raise ValueError(f'Glass ink changed the flat fill in {aa}')
    check_sketch_off(folder, 'glassSquare')


def check_window_ink(folder):
    # At the backlit street camera only, the four blue panes and surrounding
    # wall are brighter than 46. Dark pixels proxy strong strokes, not raw ink.
    for aa in ('tsr', 'taa'):
        panes = [frame(folder, aa + mode)[WINDOW_ROI].astype(float) for mode in '01']
        delta = np.abs(panes[1] - panes[0]).mean()
        print(aa, 'window stroke change MAE', delta)
        if delta < 0.8:
            raise ValueError(f'Missing stroke changes in {aa}')
    dark = []
    for mode in ('0', '100'):
        rgb = frame(folder, 'match' + mode).mean(axis=2)
        dark.append([int((rgb[y-4:y+42, 485:558] < 46).sum()) for y in WINDOW_TOPS])
    print('strong dark pixels by window', dark)
    if not all(0 < new < old for old, new in zip(*dark)):
        raise ValueError('Expected a visible but reduced rim at each opening')
    check_sketch_off(folder, 'square')


def check_variant(folder):
    # An incomplete pair should fail its own test, not fall back to the
    # simpler sketch test and silently skip the missing control frame.
    variants = [
        ('ungrouped', check_window_contours),
        ('glassSquare', check_glass_ink),
        ('square', check_window_ink),
    ]
    for prefix, check in variants:
        if any((folder / f'{prefix}{mode}-000.png').is_file() for mode in '01'):
            check(folder)
            return


def inspect(folder):
    for aa in ('tsr', 'taa'):
        for moving in (False, True):
            for mode in '01':
                sequence(folder, aa + ('pan' if moving else '') + mode, moving)
    sketch = (folder / 'match100-000.png').exists()
    check_variant(folder)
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
                changed = delta[WINDOW_ROI].mean()
                repeat = np.abs(frame(folder, 'return')[WINDOW_ROI].astype(float) - new[WINDOW_ROI]).mean()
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
