"""Inspect verify_row_lod_editor.py -ToonFarStructureTest output (NumPy + OpenCV).

All rectangles are specific to the fixed Kogecha camera and 1280x800 output.
Pan measurements follow the central facade at a nominal depth of 7300 cm.
Report the near control twice because dynamic lighting can vary between shots.
Optionally supply the -ToonFarTiming CSV path as the second argument.
"""
import csv
import sys
from pathlib import Path

import cv2
import numpy as np


def frame(folder, name, index=0):
    path = folder / f'{name}-{index:03}.png'
    image = cv2.imread(str(path))
    if image is None or image.shape != (800, 1280, 3):
        raise ValueError(f'Invalid capture {path}')
    return image


def sequence(folder, name, moving):
    previous = None
    differences = []
    contrast = []
    step = 2.5 * 640 / np.tan(np.deg2rad(31)) / 7300 if moving else 0
    for i in range(40 if moving else 32):
        image = frame(folder, name, i)
        x = 460 - step * i
        left = int(x)
        f = np.float32(x - left)
        sample = image[275:513, left:left + 159].astype(np.float32)
        crop = sample[:, :-1] * (1 - f) + sample[:, 1:] * f
        if previous is not None:
            differences.append(np.abs(crop - previous).mean())
        previous = crop
        if not moving:
            values = [image[y + 5:y + 27, 497:545].mean(axis=2).std() for y in (287, 338, 388, 439)]
            contrast.append(np.mean(values))
    print(f'{name:10} adjacent MAE {np.mean(differences):.4f}', end='')
    print(f'   window interior std {np.mean(contrast):.4f}' if contrast else '')


def inspect(folder):
    for aa in ('tsr', 'taa'):
        for moving in (False, True):
            for mode in ('013' if aa == 'tsr' else '01'):
                sequence(folder, aa + ('pan' if moving else '') + mode, moving)
    for pose in ('match', 'north', 'full', 'street'):
        old, new, preview, fill = [frame(folder, pose + str(i)) for i in range(4)]
        if np.array_equal(old, new) or np.array_equal(fill, new):
            raise ValueError(f'No fill/ink comparison in {pose}')
        blue, _, red = cv2.split(preview.astype(np.float32))
        if not (np.any(blue - red > 50) and np.any(red - blue > 50)):
            raise ValueError(f'Missing preview channels in {pose}')
    for mode in ('0', '1'):
        ink = frame(folder, 'ink' + mode).mean(axis=2) / 255
        windows = np.stack([ink[y - 4:y + 40, 485:559] for y in (287, 338, 388, 439)])
        interior = windows[:, 10:-10, 12:-12].sum()
        print(f'ink{mode} interior {interior:.2f} surround {windows.sum() - interior:.2f}')
    for control in ('depth', 'near'):
        a, b = [frame(folder, control + i) for i in ('0', '1')]
        if not (np.any(a) and np.any(b)):
            raise ValueError(f'Empty {control} control')
        print(control, 'MAE', np.abs(a.astype(float) - b).mean())
        if control == 'near':
            for extra in ('near_repeat', 'near_preview'):
                ref = frame(folder, extra)
                print(extra, 'MAE', np.abs(ref.astype(float) - b).mean())
                if ref.mean() < 0.5 * b.mean():
                    raise ValueError('Forced near view unexpectedly replaced by far diagnostic')
    print('FAR_CAPTURE_CHECK_PASS')


def timing(path):
    with path.open(encoding='utf-8-sig', newline='') as f:
        reader = csv.reader(f)
        gpu = next(reader).index('GPUTime')
        frames = np.array([float(next(reader)[gpu]) for _ in range(2060)])
    windows = frames[30:2030].reshape(40, 50)[:, 15:45]
    modes = np.array([0, 1, 1, 0, 1, 0, 0, 1] * 5)
    for mode in (0, 1):
        print('GPUTime median/P95 (ms)', mode, np.percentile(windows[modes == mode], [50, 95]))
    medians = np.median(windows, axis=1)
    paired = medians[modes == 1] - medians[modes == 0]
    print('paired median delta (ms)', np.median(paired), 'slower pairs', np.count_nonzero(paired > 0))


if __name__ == '__main__':
    inspect(Path(sys.argv[1]))
    if len(sys.argv) > 2:
        timing(Path(sys.argv[2]))
