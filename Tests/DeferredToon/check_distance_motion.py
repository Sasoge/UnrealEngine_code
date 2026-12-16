"""Check verify_distance_motion_editor.py captures. Requires Python 3, numpy and opencv-python.

Usage: python check_distance_motion.py <ToonDistance-... directory>
"""
import json
import sys
from pathlib import Path

import cv2
import numpy as np

MODES = ('hard', 'smooth')
PATHS = {'forward': 64, 'strafe': 40, 'turn': 24}
W, H = 1280, 720
Y, X = np.mgrid[:H, :W].astype(np.float32)
GRID = np.dstack((X, Y))


def load(root, label, i):
    path = root / f'{label}-{i:03}.png'
    image = cv2.imread(str(path), cv2.IMREAD_COLOR)
    if image is None or image.shape != (H, W, 3):
        raise ValueError(f'Missing or invalid frame: {path}')
    return image


def sweep(root, mode, k):
    # The left block is about 74 m away. The right block is beyond this sweep.
    stack = np.stack([load(root, f'{mode}-cut{k}', i)[270:458, 402:469].copy()
                      for i in range(25)]).astype(np.int16)
    steps = np.abs(np.diff(stack, axis=0)).mean(axis=(1, 2, 3))
    return dict(peak=float(steps.max()), endpoint=float(np.abs(stack[-1]-stack[0]).mean()),
                peak_frame=int(steps.argmax())+1)


def turn_map(index):
    # Pure rotation around world Z at fixed pitch. Project previous rays into this frame.
    delta = np.deg2rad(13 if index <= 12 else -13)
    f = (W/2) / np.tan(np.deg2rad(32))
    u, v = (X+0.5-W/2)/f, (H/2-Y-0.5)/f
    c, s = np.cos(np.deg2rad(3.4)), np.sin(np.deg2rad(3.4))
    xx = c - s*v
    xx2 = xx*np.cos(delta) + u*np.sin(delta)
    yy2 = u*np.cos(delta) - xx*np.sin(delta)
    z = c*xx2 + s*(s+c*v)
    return np.float32(np.dstack((W/2-0.5+f*yy2/z, H/2-0.5-f*(c*(s+c*v)-s*xx2)/z)))


def flow_map(before, after, estimator):
    # Use one common registration for both modes. Exclude unreliable matches
    # (including many newly occluded pixels) via forward/backward consistency.
    def gray(pair):
        mean = cv2.addWeighted(pair[0], 0.5, pair[1], 0.5, 0)
        return cv2.resize(cv2.cvtColor(mean, cv2.COLOR_BGR2GRAY), (W//2, H//2),
                          interpolation=cv2.INTER_AREA)

    a, b = gray(before), gray(after)
    forward = cv2.resize(estimator.calc(a, b, None), (W, H))*2
    reverse = cv2.resize(estimator.calc(b, a, None), (W, H))*2
    coord = GRID + forward
    error = forward + cv2.remap(reverse, coord, None, cv2.INTER_LINEAR)
    return coord, np.sum(error**2, axis=2) < 1.5**2


def trajectory(root, path, count):
    def pair(i):
        return [load(root, f'{mode}-{path}', i) for mode in MODES]

    estimator = cv2.DISOpticalFlow_create(cv2.DISOPTICAL_FLOW_PRESET_FAST)
    rotations = [turn_map(1), turn_map(13)]
    prev = pair(0)
    residuals = []
    coverage = []
    for i in range(1, count+1):
        cur = pair(i)
        if path == 'turn':
            uv, valid = rotations[int(i > 12)], True
        else:
            uv, valid = flow_map(prev, cur, estimator)
        keep = valid & (uv[..., 0] >= 1) & (uv[..., 0] < W-2) & (uv[..., 1] >= 1) & (uv[..., 1] < H-2)
        coverage.append(float(keep.mean()))
        if coverage[-1] < 0.15:
            raise ValueError(f'Insufficient motion overlap in {path} frame {i}')
        residuals.append([float(np.mean(cv2.mean(cv2.absdiff(a, cv2.remap(b, uv, None, cv2.INTER_LINEAR)),
                                                keep.astype(np.uint8))[:3]))
                          for a, b in zip(prev, cur)])
        if i == count:
            # Where the final pose has no reliable correspondence in the previous
            # pose, measure recovery separately. This is a proxy, not a depth test.
            if path == 'turn':
                back, reliable = rotations[0], True
            else:
                back, reliable = flow_map(cur, prev, estimator)
            uncertain = ~(reliable & (back[..., 0] >= 1) & (back[..., 0] < W-2)
                          & (back[..., 1] >= 1) & (back[..., 1] < H-2))
        prev = cur
    stats = {'mean_valid_fraction': float(np.mean(coverage)),
             'uncertain_fraction': float(uncertain.mean())}
    if uncertain.sum() < 100:
        raise ValueError(f'Insufficient newly exposed or unmatched pixels for {path}')
    for m, mode in enumerate(MODES):
        name = f'{mode}-{path}'
        ref = load(root, name+'-settled', 0)
        # The camera is stationary here. Include disoccluded regions in full.
        hold, recovery = [], []
        for i in range(12):
            diff = cv2.absdiff(load(root, name+'-hold', i), ref)
            hold.append(float(diff.mean()))
            recovery.append(float(diff[uncertain].mean()))
        stats[mode] = dict(motion_mean=float(np.mean(residuals, axis=0)[m]),
                           motion_peak=float(np.max(residuals, axis=0)[m]),
                           hold_first=hold[0], hold_tail=float(np.mean(hold[-4:])),
                           unmatched_first=recovery[0], unmatched_tail=float(np.mean(recovery[-4:])),
                           pose_delta=float(cv2.absdiff(load(root, name, 0), load(root, name, count//2)).mean()))
    return stats


def main(root):
    cv2.setNumThreads(4)
    errors = []
    results = {}
    for k in range(3):
        data = {m: sweep(root, m, k) for m in MODES}
        results[f'cut{k}'] = data
        for i in [0, 24]:
            a, b = [load(root, f'{m}-cut{k}', i) for m in MODES]
            if cv2.absdiff(a, b)[270:458, 402:469].mean() > 3:
                errors.append(f'cut{k}: mismatched endpoint {i}')
        if data['hard']['endpoint'] < 5 or abs(data['smooth']['endpoint']-data['hard']['endpoint']) > 3:
            errors.append(f'cut{k}: check fixture, endpoints or near-light probe')
        if data['smooth']['peak'] > 0.6 * data['hard']['peak']:
            errors.append(f'cut{k}: insufficient jump reduction')
    for k in range(4):
        # Force mode must take precedence. Coincident cuts in the automatic
        # cases should blend on the test wall, where the threshold is 76 m.
        def diff(label):
            a, b = [load(root, m+'-'+label, k) for m in MODES]
            return float(cv2.absdiff(a, b)[270:458, 402:469].mean())
        results[f'tier{k}'] = dict(forced=diff('fixed'), automatic=diff('tier'))
        if results[f'tier{k}']['forced'] > 2 or results[f'tier{k}']['automatic'] < 3:
            errors.append(f'tier{k}: missing automatic blend or forced-tier mismatch')
    for path, count in PATHS.items():
        data = trajectory(root, path, count)
        results[path] = data
        if min(data[m]['pose_delta'] for m in MODES) < 5:
            errors.append(f'{path}: camera did not move enough')
        for key in ('motion_mean', 'motion_peak', 'hold_first', 'hold_tail', 'unmatched_first', 'unmatched_tail'):
            if data['smooth'][key] > 1.15*data['hard'][key] + 0.4:
                errors.append(f'{path}: regression in {key}')
    report = json.dumps(dict(results=results, errors=errors), indent=2)
    (root / 'metrics.json').write_text(report+'\n', encoding='utf8')
    print(report)
    if errors:
        raise SystemExit(1)


if __name__ == '__main__':
    main(Path(sys.argv[1]))
