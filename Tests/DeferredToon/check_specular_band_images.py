"""Validate GPU captures from verify_specular_bands_editor.py (NumPy/Pillow)."""
import sys
from pathlib import Path
import numpy as np
from PIL import Image, ImageFilter
root=Path(sys.argv[1]) if len(sys.argv)>1 else Path('Project/test/Saved/Automation/SpecularBands')
def read(name): return np.asarray(Image.open(root/(name+'.png')).convert('RGB'))
levels=read('levels')
# Allow the small channel rounding differences in a displayed neutral ramp.
assert np.ptp(levels.astype(int), axis=2).max() <= 2, 'Mask must be grayscale'
# A subpixel boundary may mix two adjacent levels. Pixels between them
# must have support from both plateau colours in their immediate neighbourhood.
gray = levels[:,:,0].astype(int)
palette = (0, 77, 153, 255)
plateaus = [abs(gray - level) <= 3 for level in palette]
assert all(mask.any() for mask in plateaus), 'Missing authored plateau'
near = [np.asarray(Image.fromarray(mask).filter(ImageFilter.MaxFilter(3))) for mask in plateaus]
edges = ~np.logical_or.reduce(plateaus)
assert edges.any(), 'No subpixel coverage in the test highlight'
for i in range(len(palette) - 1):
    between = edges & (gray > palette[i]) & (gray < palette[i + 1])
    assert not (between & ~(near[i] & near[i + 1])).any(), 'Interpolated value outside a band boundary'
for name in ['sorted','exposure','intensity']:
    assert np.array_equal(levels,read(name)), name+' changed the selected bands'
assert not read('zero-light').any(), 'Zero native light must not create highlights'
assert np.array_equal(read('empty'),read('single')), 'Empty bands must preserve single-band fallback'
assert np.array_equal(levels,read('styled-multi')), 'Neutral unit-intensity styled output must retain the mask coverage'
print('PASS: band interiors and subpixel coverage, grayscale, ordering, exposure, intensity, zero light, fallback, styled output')
