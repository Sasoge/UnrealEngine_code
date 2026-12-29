"""Check the dedicated street mirror fixture from verify_mirror_ink_editor.py."""
import json
from pathlib import Path
import sys
import numpy as np
from PIL import Image, ImageFilter

folder = Path(sys.argv[1])


# The primary light band on the glass can cross the upper facade and the
# right side of the cloud edge. Sample reflected lines below and to the left
# of it, and keep an independent check on the primary band itself.
BUILDING = (1040, 680, 1200, 890)
CLOUD_EDGE = (1040, 415, 1075, 428)
CLOUD_FILL = (1100, 360, 1180, 393)


def region(name, box):
    with Image.open(folder / (name + ".png")) as image:
        assert image.size == (2564, 1344), (name, image.size)
        return np.asarray(image.crop(box).convert("RGB"))


def coverage(name, box=BUILDING):
    rgb = region(name, box)
    assert np.ptp(rgb, axis=2).max() <= 1, ("color leaking into outline mask", name)
    return rgb[:, :, 0]


for mode in ("taa", "native", "tsr", "early", "off"):
    assert coverage(mode + "_off").max() <= 1, ("mirror disabled", mode)
    mask = coverage(mode + "_mask")
    fraction = (mask > 25).mean()
    assert .025 < fraction < .30, ("missing or filled mirror", mode, fraction)
    assert coverage(mode + "_off", CLOUD_EDGE).max() <= 1, ("disabled sky ink", mode)
    clouds = (coverage(mode + "_mask", CLOUD_EDGE) > 25).mean()
    assert .01 < clouds < .45, ("missing or filled cloud boundary", mode, clouds)
    assert coverage(mode + "_mask", CLOUD_FILL).max() <= 1, ("ink on flat sky", mode)
    print(mode, "mirror outline fraction", round(float(fraction), 4), "cloud", round(float(clouds), 4))

# A visible cloud edge must darken, while the reflective surface's own band stays unchanged.
darkening = region("cloud_fill", CLOUD_EDGE).astype(float) - region("cloud_ink", CLOUD_EDGE)
assert (darkening.mean(axis=2) > 12).mean() > .01, "cloud mask did not reach FinalInk"
glass = (1210, 356, 1345, 480)
primary = coverage("taa_off", glass)
assert primary.max() > 25, "missing primary lighting band on glass"
extra = coverage("taa_mask", glass).astype(float) - primary
assert (extra > 25).mean() < .002, "duplicated primary lighting band on mirror"

for name in ("zero", "depth"):
    assert coverage(name).max() <= 1, ("unexpected mirror contribution", name)

orbit = (1040, 355, 1450, 890)
first = coverage("stop", orbit)
stable = coverage("rest", orbit)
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
        guide = resources["DeferredToon.IndirectSpecular"]["UniqueResourceName"] + ".mip0"
        assert guide in mirror["InputResources"], ("missing environment guide", view)
        desc = resources[target]
        assert desc["Format"] == "PF_FloatRGBA" and "UAV" in desc["Flags"], (view, desc)
        mip = desc["UniqueResourceName"] + ".mip0"
        assert mip in mirror["OutputResources"] and mip not in mirror["InputResources"], (view, mirror)
        print("In-place mirror ink", view, target, desc["ByteSize"], "bytes")

print("PASS: combined mirror coverage, sky, fallback, isolation, motion and history reset")
