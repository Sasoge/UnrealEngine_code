"""Validate GPU captures from verify_specular_bands_editor.py (NumPy/Pillow)."""
import sys
from pathlib import Path
import numpy as np
from PIL import Image
root=Path(sys.argv[1]) if len(sys.argv)>1 else Path('Project/test/Saved/Automation/SpecularBands')
def read(name): return np.asarray(Image.open(root/(name+'.png')).convert('RGB'))
levels=read('levels')
assert np.array_equal(levels[:,:,0],levels[:,:,1]) and np.array_equal(levels[:,:,0],levels[:,:,2]), 'Mask must be grayscale'
values=np.unique(levels[:,:,0])
assert len(values)==4 and np.allclose(values,[0,76.5,153,255],atol=3), values
for name in ['sorted','exposure','intensity']:
    assert np.array_equal(levels,read(name)), name+' changed the selected bands'
assert not read('zero-light').any(), 'Zero native light must not create highlights'
assert np.array_equal(read('empty'),read('single')), 'Empty bands must preserve single-band fallback'
assert np.array_equal(levels,read('styled-multi')), 'Neutral unit-intensity styled output must retain discrete levels'
print('PASS: discrete levels, grayscale, ordering, exposure, intensity, zero light, fallback, styled output')
