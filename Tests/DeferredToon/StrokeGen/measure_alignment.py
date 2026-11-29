"""Measure StrokeGen outer-wall alignment from the -strokealignment editor fixture."""
import argparse
from pathlib import Path

import numpy as np
from PIL import Image


def wall_error(folder, name, rows, columns):
    mask = np.asarray(Image.open(folder / f"{name}_mask.png").convert("RGBA"))[:, :, 3]
    ink = np.asarray(Image.open(folder / f"{name}_ink.png").convert("L"), dtype=float)
    errors = []
    for y in rows:
        inside = mask[y, columns] > 127
        boundaries = np.flatnonzero(inside[:-1] & ~inside[1:])
        if len(boundaries) != 1:
            continue
        boundary = columns.start + boundaries[0] + 0.5
        x = np.arange(int(boundary) - 7, int(boundary) + 10)
        weight = np.maximum(0, np.median(ink[y, x[[0, -1]]]) - ink[y, x] - 10)
        if weight.max() >= 70:
            errors.append(np.average(x, weights=weight) - boundary)
    if len(errors) < 0.9 * len(rows):
        raise ValueError(f"{name}: expected a continuous visible wall edge")
    return np.median(errors), np.percentile(np.abs(errors), 95)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("folder", type=Path)
    args = parser.parse_args()
    for name, rows, columns in (("close", range(402, 505), slice(468, 508)),
                                ("near", range(452, 508), slice(440, 483))):
        median, p95 = wall_error(args.folder, name, rows, columns)
        print(f"{name}: median signed {median:.2f} px, P95 absolute {p95:.2f} px")
        if p95 > 1:
            raise SystemExit("Ink is more than a pixel from the visible silhouette")
