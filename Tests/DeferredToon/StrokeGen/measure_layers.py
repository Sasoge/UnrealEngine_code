"""Validate the selected building's isolated ink from verify_editor.py -strokelayers."""
import argparse
from pathlib import Path

import numpy as np
from PIL import Image, ImageFilter


def measure(folder):
    # Allow for pen width, filtering, and rounding of the independent stencil capture.
    with Image.open(folder / "target.png") as target:
        target_support = np.asarray(target.getchannel("A").filter(ImageFilter.MaxFilter(7))) > 0

    names = ("off", "geometry", "diffuse", "highlight", "combined", "all", "material_ao",
             "indirect_ao", "indirect_diffuse", "reflection", "shadow_texture", "highlight_off")
    masks = {}
    for name in names:
        with Image.open(folder / f"{name}.png") as image:
            ink = np.asarray(image.convert("RGB")).max(axis=2) < 120
        masks[name] = ink
        outside = np.count_nonzero(ink & ~target_support)
        print(f"{name:16} {ink.sum():6} dark pixels, {outside} outside target tolerance")
        if outside:
            raise ValueError(f"{name} has stray ink outside the building")

    if masks["off"].any() or masks["highlight_off"].any():
        raise ValueError("Ink remains with all sources or the direct specular contribution disabled")
    for name in ("geometry", "diffuse", "highlight"):
        if not masks[name].any():
            raise ValueError(f"Missing {name} ink in Level_Day")
    if not (masks["combined"] & ~masks["geometry"]).any():
        raise ValueError("Enabling the lighting sources added no ink")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("folder", type=Path)
    measure(parser.parse_args().folder)
