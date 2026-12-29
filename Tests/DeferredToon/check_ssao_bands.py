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
    for mode in ('1', '2', '3'):
        delta = base.astype(np.int16) - frame(mode)
        assert (delta > 5).mean() > 0.015, (view, mode, 'no diffuse band')
        assert (delta < -5).mean() < 0.01, (view, mode, 'unexpected brightening')
    for a, b in (('0', 'strength0'), ('2', 'single'), ('off0', 'off2'),
                 ('0', 'strength0_3'), ('3', 'single3'), ('off0', 'off3')):
        delta = cv2.absdiff(frame(a), frame(b))
        assert (delta > 5).mean() < 0.012, (view, a, b, 'fallback or batch mismatch')

    raw = frame('mask55_2')
    assert np.ptp(raw) > 50, (view, 'missing native SSAO')
    counts = []
    for mode in ('1', '2', '3'):
        mask = (frame('mask51_' + mode) < 128).astype(np.uint8)
        _, _, stats, _ = cv2.connectedComponentsWithStats(mask, connectivity=8)
        tiny = int(np.count_nonzero(stats[1:, cv2.CC_STAT_AREA] <= 4))
        counts.append(tiny)
        assert 0.015 < mask.mean() < 0.15, (view, mode, mask.mean())
        print(f'{view} mode {mode} dark coverage {mask.mean():.2%}, tiny components {tiny}')
    assert counts[1] < counts[0] * 0.5, (view, 'mean filter ineffective', counts)
    assert counts[2] <= counts[1], (view, 'stable mask fragmented', counts)
    stable = frame('mask51_3')
    # Compare against the same stable filter fed by the native dual-level signal.
    # Explicit AO levels must win even with SingleLevel enabled.
    reference = frame('native_levels') < 128
    manual = frame('explicit_two') < 128
    optimized = stable < 128
    error = (reference != optimized).mean()
    overlap = (reference & optimized).sum() / max(1, (reference | optimized).sum())
    print(f'{view} single-level changed {error:.2%}, mask IoU {overlap:.3f}')
    assert (reference != manual).mean() < 0.001, (view, 'explicit AO levels ignored')
    assert (optimized != (frame('automatic') < 128)).mean() < 0.001, (view, 'automatic stable mode')
    assert error < 0.012 and overlap > 0.80, (view, 'contact footprint changed')
    assert abs(reference.mean() - optimized.mean()) < 0.007, (view, 'dark area drift')
    native = frame('native_color')
    assert (cv2.absdiff(native, frame('automatic_off')) > 5).mean() < 0.012, (view, 'automatic bypass')
    assert (cv2.absdiff(native, base) > 5).mean() < 0.015, (view, 'ungraded lighting drift')
    # Allow the edge coverage produced by TSR.
    assert ((stable > 5) & (stable < 236)).mean() < 0.012, (view, 'soft interiors')


def check_rack(folder):
    # Static rack, pipes, drums and rear wall. Count large changes between
    # successive captures, including every jitter phase, in display units.
    for label, threshold, limit in (('band', 64, 2400), ('beauty', 4, 1800),
                                    ('binary', 64, 600), ('stable', 4, 800)):
        previous = None
        jumps = []
        for i in range(18):
            path = folder / f'rack_{label}_{i:02d}.png'
            image = cv2.imread(str(path), cv2.IMREAD_GRAYSCALE)
            assert image is not None and image.shape == (1020, 2092), path
            roi = image[165:780, 490:1670]
            if label in ('band', 'binary'):
                assert 0.025 < (roi < 128).mean() < 0.10, (path, 'lost contact shadow')
            if previous is not None:
                jumps.append(np.count_nonzero(cv2.absdiff(roi, previous) > threshold))
            previous = roi
        print(f'rack {label} mean changing pixels per pair: {np.mean(jumps):.1f}')
        assert np.mean(jumps) < limit, (label, 'unstable at threshold 0.65', jumps)


def check_wall(folder):
    def coverage(label):
        image = cv2.imread(str(folder / f'{label}.png'), cv2.IMREAD_GRAYSCALE)
        assert image is not None and image.shape == (1020, 2092), label
        return (image < 128).mean()

    # A camera cut and a threshold change must both discard stale decisions.
    assert abs(coverage('cut') - coverage('settled')) < 0.01
    assert abs(coverage('reset') - coverage('wall')) < 0.01
    assert coverage('wall') > coverage('settled') + 0.01

    def frame(label):
        image = cv2.imread(str(folder / f'controls_{label}.png'), cv2.IMREAD_GRAYSCALE)
        assert image is not None and image.shape == (730, 1306), label
        return image.astype(np.int16)

    for a, b in (('profile', 'forced'), ('profile', 'local'),
                 ('off', 'zero'), ('off', 'low'), ('mixed', 'single')):
        assert (np.abs(frame(a) - frame(b)) > 5).mean() < 0.012, (a, b)
    assert (frame('off') - frame('profile') > 5).mean() > 0.012

    # Check which side changed against each uniform-mode reference. A cache
    # keyed only by threshold would produce one of them across both boxes.
    mixed = frame('dual_batch')
    for a, b in (('dual_batch', 'dual_serial'), ('dual_all', 'dual_local')):
        assert (np.abs(frame(a) - frame(b)) > 5).mean() < 0.002, (a, b)
    for label, side in (('stable_all', 0), ('dual_all', 1)):
        changed = np.abs(frame(label) - mixed) > 5
        counts = changed.reshape(730, 2, 653).sum(axis=(0, 2))
        print(f'{label} vs mixed modes, left and right: {counts}')
        assert counts[side] > max(500, counts[1 - side] * 3), label

    # The two boxes meet near the center. Exclude their seam when comparing
    # against the uniform references, but include it for batch equivalence.
    high, low = frame('dual_local'), frame('dual_low')
    for side, columns in enumerate((slice(0, 620), slice(686, None))):
        assert (np.abs(high - low)[:, columns] > 5).mean() > 0.01, side
        paired = frame(f'paired_{side}')
        assert (np.abs(paired - frame(f'paired_serial_{side}')) > 5).mean() < 0.002, side
        for label, ref in ((side, high), (1 - side, low)):
            error = np.abs(frame(f'paired_{label}') - ref)[:, columns]
            assert (error > 5).mean() < 0.002, (side, label)

    # The palette changes contact color, never the underlying mask.
    contact = frame('mask_before') < 128
    assert (contact != (frame('mask_after') < 128)).mean() < 0.001
    def color(label):
        return cv2.imread(str(folder / f'controls_{label}.png')).astype(np.int16)

    tinted = color('palette')
    for label in ('palette_single', 'palette_local'):
        assert (np.abs(tinted - color(label)) > 6).mean() < 0.012, label
    kernel = np.ones((7, 7), np.uint8)
    core = cv2.erode(contact.astype(np.uint8), kernel) > 0
    outside = cv2.dilate(contact.astype(np.uint8), kernel) == 0
    delta = (tinted - color('profile'))[:, :, 2]
    assert (delta[core] > 8).mean() > 0.20, 'missing deep AO endpoint'
    assert (np.abs(delta[outside]) > 8).mean() < 0.01, 'palette leaked out of AO'
    # View 128 isolates the available AO line. Its strength affects the final
    # image only at that line, before taking the maximum with other ink sources.
    assert (contact != (frame('ink_mask') < 128)).mean() < 0.001
    contour = frame('contour') > 36
    assert contour.sum() > 500
    changes = [(frame('palette') - frame(name))[contour].mean() for name in ('mute', 'light', 'ink')]
    print('AO contour mean darkening, mute / light / full:', changes)
    assert abs(changes[0]) < 1 and changes[0] + 1 < changes[1] < changes[2] - 1
    away = cv2.dilate(contour.astype(np.uint8), kernel) == 0
    assert (np.abs(frame('palette') - frame('ink'))[away] > 6).mean() < 0.01
    for name in ('ink_single', 'ink_local'):
        assert np.abs(frame(name) - frame('ink'))[contour].mean() < 3, name

    for label, side in (('mixed', 0), ('reverse', 1)):
        changed = frame('reference') - frame(label) > 5
        counts = changed.reshape(730, 2, 653).sum(axis=(0, 2))
        print(f'{label} darkened pixels, left and right: {counts}')
        assert counts[side] > max(15000, counts[1 - side] * 4), label


if __name__ == '__main__':
    for camera in ('corner', 'front'):
        check(Path(sys.argv[1]), camera)
    check_rack(Path(sys.argv[1]))
    check_wall(Path(sys.argv[1]))
