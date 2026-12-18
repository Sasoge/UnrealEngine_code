"""Compare the same top balcony crop for the baseline and automatic geometric LOD."""

from pathlib import Path
import sys
import cv2
import numpy as np

root = Path(sys.argv[1])
for mode in ["base", "geo"]:
    for start, end in [(48, 80), (80, 104)]:
        samples = []
        for i in range(start, end):
            name = root / f"{mode}-{i:03}.png"
            im = cv2.imread(str(name))
            if im is None or im.shape != (1066, 1270, 3):
                raise RuntimeError(name)
            pos = 591.0 - max(i - 79, 0) * 2.5 * 635.0 / 3280.0
            x = int(pos)
            t = pos - x
            samples.append((1 - t) * im[521:545, x : x + 88] + t * im[521:545, x + 1 : x + 89])
        diff = np.abs(np.diff(np.stack(samples), axis=0))
        print(
            mode,
            start,
            "whole / inside / 95th percentile",
            diff.mean(),
            diff[:, 4:-4, 3:-3].mean(),
            np.percentile(diff, 95),
        )
