"""Compare matched Level_Day captures from verify_editor and verify_motion_editor."""
import argparse
from pathlib import Path

import numpy as np
from PIL import Image


def luminance(path):
    with Image.open(path) as image:
        if image.size != (800, 480):
            raise ValueError(f"Expected an 800 x 480 capture at {path}")
        return np.asarray(image.convert("L"), dtype=float)


def roof_error(folder):
    image = luminance(folder / "building_ink.png")
    columns = np.arange(320, 575)
    centers = []
    for x in columns:
        y = int(13 + (x - 309) * 0.146)
        profile = image[y-5:y+6, x]
        ink = np.maximum(0, np.median(profile[[0, -1]]) - profile - 3)
        centers.append(np.average(np.arange(y-5, y+6), weights=ink))
    trend = np.polyval(np.polyfit(columns, centers, 1), columns)
    return np.sqrt(np.mean((centers - trend) ** 2))


def frame_changes(before, after, phase):
    # Skip startup captures for the static test. Movement starts after convergence.
    indices = range(2 if phase == "static" else 0, 8)
    runs = [np.stack([luminance(folder / f"{phase}_{i}.png") for i in indices])
            for folder in (before, after)]
    support = np.concatenate(runs).min(axis=0) < 140
    return [np.abs(np.diff(frames, axis=0))[:, support].mean() for frames in runs]


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("before_still", "after_still", "before_motion", "after_motion"):
        parser.add_argument(name, type=Path)
    args = parser.parse_args()
    print("Roof RMS (input px):", roof_error(args.before_still), roof_error(args.after_still))
    for phase in ("static", "pan"):
        print(phase, "mean absolute 8-bit frame change:", *frame_changes(args.before_motion, args.after_motion, phase))
