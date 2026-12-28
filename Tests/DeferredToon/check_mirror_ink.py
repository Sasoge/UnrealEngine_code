"""Check the dedicated street mirror fixture from verify_mirror_ink_editor.py."""
import json
from pathlib import Path
import sys
import numpy as np
from PIL import Image, ImageFilter

folder = Path(sys.argv[1])


def coverage(name):
    with Image.open(folder / (name + ".png")) as image:
        assert image.size == (2564, 1344), (name, image.size)
        # Keep the rim and the small mark on the glass outside the measurement.
        rgb = np.asarray(image.crop((1040, 450, 1450, 890)).convert("RGB"))
    assert np.ptp(rgb, axis=2).max() <= 1, ("color leaking into outline mask", name)
    return rgb[:, :, 0]


for mode in ("taa", "native", "tsr", "early", "off"):
    assert coverage(mode + "_off").max() <= 1, ("mirror disabled", mode)
    mask = coverage(mode + "_mask")
    fraction = (mask > 25).mean()
    assert .025 < fraction < .30, ("missing or filled mirror", mode, fraction)
    print(mode, "mirror outline fraction", round(float(fraction), 4))

for name in ("zero", "depth"):
    assert coverage(name).max() <= 1, ("unexpected mirror contribution", name)

first = coverage("stop")
stable = coverage("rest")
assert stable.mean() > 4 and first.mean() > .60 * stable.mean(), "mirror ink lost during orbit"
support = np.asarray(Image.fromarray(stable).filter(ImageFilter.MaxFilter(9))) > 6
assert ((first > 25) & ~support).mean() < .001, "mirror ink outside current contours"


def dump_records(path):
    # DumpGPU concatenates JSON objects without a surrounding array.
    data = path.read_text(encoding="utf-8-sig").strip()
    while data:
        obj, end = json.JSONDecoder().raw_decode(data)
        yield obj
        data = data[end:].lstrip()


if (folder / "rdg").exists():
    for view, target in (("0", "Toon.BarInk"), ("120", "DeferredToon.InkInput")):
        base, = (folder / "rdg" / view).glob("*/Base")
        resources = {r["Name"]: r for r in dump_records(base / "ResourceDescs.json")}
        mirror, = (p for p in dump_records(base / "Passes.json") if p["EventName"] == "ToonSDF.MirrorInk")
        assert "ToonSDF.CombinedInk" not in resources, ("unexpected temporary ink", view)
        desc = resources[target]
        assert desc["Format"] == "PF_FloatRGBA" and "UAV" in desc["Flags"], (view, desc)
        mip = desc["UniqueResourceName"] + ".mip0"
        assert mip in mirror["OutputResources"] and mip not in mirror["InputResources"], (view, mirror)
        print("In-place mirror ink", view, target, desc["ByteSize"], "bytes")

print("PASS: combined mirror coverage, fallback, isolation, motion and history reset")
