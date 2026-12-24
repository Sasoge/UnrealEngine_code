"""Check the ordinary PIE frames produced by verify_ssao_bands_editor.py."""
from pathlib import Path
import sys

import cv2
import numpy as np


def read(folder, view, label):
    path = folder / f'{view}_{label}.png'
    image = cv2.imread(str(path), cv2.IMREAD_GRAYSCALE)
    assert image is not None and image.shape == (1344, 2564), path
    return image


def check(folder, view):
    def frame(label):
        return read(folder, view, label)

    # The scene has subpixel jitter. Compare large differences, not raw hashes.
    base = frame('0')
    for mode in ('1', '2'):
        delta = base.astype(np.int16) - frame(mode)
        assert (delta > 5).mean() > 0.015, (view, mode, 'no diffuse band')
        assert (delta < -5).mean() < 0.01, (view, mode, 'unexpected brightening')
    for a, b in (('0', 'strength0'), ('2', 'single'), ('off0', 'off2')):
        delta = cv2.absdiff(frame(a), frame(b))
        assert (delta > 5).mean() < 0.012, (view, a, b, 'fallback or batch mismatch')

    raw = frame('mask55_2')
    assert np.ptp(raw) > 50, (view, 'missing native SSAO')
    counts = []
    for mode in ('1', '2'):
        mask = (frame('mask51_' + mode) < 128).astype(np.uint8)
        _, _, stats, _ = cv2.connectedComponentsWithStats(mask, connectivity=8)
        tiny = int(np.count_nonzero(stats[1:, cv2.CC_STAT_AREA] <= 4))
        counts.append(tiny)
        assert 0.015 < mask.mean() < 0.15, (view, mode, mask.mean())
        print(f'{view} mode {mode} dark coverage {mask.mean():.2%}, tiny components {tiny}')
    assert counts[1] < counts[0] * 0.5, (view, 'mean filter ineffective', counts)


def check_rack(folder):
    # Static rack, pipes, drums and rear wall. Count large changes between
    # successive captures, including every jitter phase, in display units.
    for label, threshold, limit in (('band', 64, 2400), ('beauty', 4, 1800)):
        previous = None
        jumps = []
        for i in range(18):
            path = folder / f'rack_{label}_{i:02d}.png'
            image = cv2.imread(str(path), cv2.IMREAD_GRAYSCALE)
            assert image is not None and image.shape == (1020, 2092), path
            roi = image[165:780, 490:1670]
            if label == 'band':
                assert 0.025 < (roi < 128).mean() < 0.10, (path, 'lost contact shadow')
            if previous is not None:
                jumps.append(np.count_nonzero(cv2.absdiff(roi, previous) > threshold))
            previous = roi
        print(f'rack {label} mean changing pixels per pair: {np.mean(jumps):.1f}')
        assert np.mean(jumps) < limit, (label, 'unstable at threshold 0.65', jumps)


if __name__ == '__main__':
    for camera in ('corner', 'front'):
        check(Path(sys.argv[1]), camera)
    check_rack(Path(sys.argv[1]))
