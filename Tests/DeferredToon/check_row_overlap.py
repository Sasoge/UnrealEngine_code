"""Analyze -ToonOverlapTest or -ToonStackTest captures and optional GPUTime CSV."""
import sys
from pathlib import Path

import cv2
import numpy as np

from check_far_structure import timing


def read(folder, label, i=0, size=(702, 852)):
    path = folder / f'{label}-{i:03}.png'
    image = cv2.imread(str(path))
    if image is None or image.shape != (*size, 3):
        raise ValueError(f'Missing or wrong-sized PIE capture {path}')
    return image


def position(x, y, frame):
    # Rotate the original pixel rays into the new view. The PIE camera keeps
    # its vertical FOV (16:9 sensor); a yaw pan needs no depth approximation.
    f = 351 * (16 / 9) / np.tan(np.deg2rad(103.57 / 2))
    pitch = np.deg2rad(-1.22)
    yaw = np.deg2rad(0.05 * frame)
    right, up = (x - 425.5) / f, (350.5 - y) / f
    forward = np.cos(pitch) - up * np.sin(pitch)
    dz = np.sin(pitch) + up * np.cos(pitch)
    dx = forward * np.cos(yaw) + right * np.sin(yaw)
    dy = right * np.cos(yaw) - forward * np.sin(yaw)
    scale = f / (dx * np.cos(pitch) + dz * np.sin(pitch))
    return 425.5 + scale * dy, 350.5 - scale * (dz * np.cos(pitch) - dx * np.sin(pitch))


def green(image):
    b, g, r = cv2.split(image)
    return (g > 150) & (g > 1.25 * r) & (g > 1.25 * b)


def inspect_stack(folder):
    # Sample the long row and the face-on return section independently.
    size = (1170, 1402)
    for name, strip, control in [
        ('clip', np.s_[629:679, 636:654], np.s_[590:710, 670:787]),
        ('save', np.s_[690:741, 661:676], np.s_[662:770, 694:796]),
    ]:
        for scale in (100, 67):
            label = name + str(scale)
            active = green(read(folder, label + 'D', size=size))
            samples = []
            for i in range(32):
                frame = cv2.cvtColor(read(folder, label, i, size), cv2.COLOR_BGR2GRAY)
                samples.append(np.concatenate([frame[strip].ravel(), frame[control].ravel()]))
            delta = np.abs(np.diff(np.asarray(samples, dtype='f'), axis=0))
            n = active[strip].size
            print(label, 'green %.3f control %.3f, gray MAD %.3f control %.3f' %
                  (active[strip].mean(), active[control].mean(), delta[:, :n].mean(), delta[:, n:].mean()))
            if active[strip].mean() < 0.75 or active[control].mean() > 0.01:
                raise AssertionError(f'Incorrect grazing coverage in {label}')
            # The uncorrected strips fluctuated by 5-28 levels. Allow headroom
            # over the observed <0.4 while catching a noisy but green row.
            if delta[:, :n].mean() > 2.0:
                raise AssertionError(f'Unstable row color in {label}')

    # The far end of this specific balcony lies 935 cm ahead. Track a
    # narrow horizontal band near eye height, excluding the adjacent row.
    def project(offset, distance):
        yaw = np.deg2rad(7.197)
        f = 585 * (16 / 9) / np.tan(np.deg2rad(113 / 2))
        return int(701 + f * np.tan(np.arctan(offset / distance) - yaw))

    for offset in (10, 18, 24, 36, 44, 48, 54, 68, 92, 140):
        mask = green(read(folder, f'side{offset}', size=size))
        count = mask[633:659, project(offset, 935):project(offset, 505)].sum()
        print('offset', offset, 'cm, green pixels', count)
        if count == 0:
            raise AssertionError(f'Entire row lost at {offset} cm')


def inspect(folder):
    # Two slanted strips inside the rails, excluding handrails and posts.
    y, x = np.indices((702, 852))
    run = (x >= 439) & (x < 485)
    q = x - 437
    upper = run & (y > 284 - 1.06*q) & (y < 316 - 0.18*q)
    lower = run & (y > 438 + 1.34*q) & (y < 472 + 2.25*q)
    near = (x >= 572) & (x < 656) & (y >= 160) & (y < 275)
    masks = [upper, lower, near]

    for label in ('debug0', 'debug1'):
        active = green(read(folder, label))
        fractions = [active[mask].mean() for mask in masks]
        print(label, 'overlap preview fraction (upper, lower, near)', np.round(fractions, 3))
        if fractions[2] > 0.01 or (label == 'debug0' and max(fractions) > 0.01):
            raise AssertionError('Unexpected overlap outside the target rows')
        if label == 'debug1' and min(fractions[:2]) < 0.75:
            raise AssertionError('Grazing rows did not engage')
    if green(read(folder, 'front'))[330:373, 280:572].mean() > 0.01:
        raise AssertionError('Front-facing balcony was merged')

    def measure(label, moving):
        rows = []
        pixels = np.stack([np.concatenate([a[m] for m in masks]) for a in (x, y)])
        for i in range(40 if moving else 32):
            gray = cv2.cvtColor(read(folder, label, i), cv2.COLOR_BGR2GRAY)
            if moving:
                u, v = position(*pixels, i)
                sample = cv2.remap(gray, u.astype('f'), v.astype('f'), cv2.INTER_LINEAR).ravel()
            else:
                sample = gray[pixels[1], pixels[0]]
            rows.append(sample)
        delta = np.abs(np.diff(np.array(rows, dtype='f'), axis=0)).mean(axis=0)
        return np.array([a.mean() for a in np.split(delta, np.cumsum([m.sum() for m in masks[:-1]]))])

    for prefix in ('tsr100_', 'tsr67_', 'taa100_', 'tsr100_pan', 'tsr67_pan'):
        before, after = (measure(prefix + str(mode), 'pan' in prefix) for mode in (0, 1))
        print(prefix, 'gray MAD (upper, lower, near)', before.round(3), '->', after.round(3))
        if 'pan' not in prefix and np.any(after[:2] >= before[:2]):
            raise AssertionError(f'No static improvement in {prefix}')


if __name__ == '__main__':
    root = Path(sys.argv[1])
    if (root / 'clip100-000.png').exists():
        inspect_stack(root)
    else:
        inspect(root)
    if len(sys.argv) > 2:
        timing(Path(sys.argv[2]))
