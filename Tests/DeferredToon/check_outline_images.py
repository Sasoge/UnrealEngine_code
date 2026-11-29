"""Image assertions for verify_outline_editor.py. Requires Pillow and NumPy."""
import argparse
from pathlib import Path
import numpy as np
from PIL import Image, ImageFilter

def check(folder):
    def rgb(name): return np.asarray(Image.open(folder / (name + '.png')).convert('RGB')).astype(np.int16)
    def mask(name): return rgb(name).max(axis=2) > 8
    base = rgb('baseline')
    for name in ['zero-opacity', 'disabled']:
        error = np.abs(base-rgb(name))
        assert error.max() <= 1, (name, int(error.max()))
    silhouette, bands, union = mask('silhouette'), mask('bands'), mask('mask')
    assert 300 < silhouette.sum() < base.shape[0]*base.shape[1]*.05, int(silhouette.sum())
    assert 100 < bands.sum() < base.shape[0]*base.shape[1]*.05, int(bands.sum())
    assert np.array_equal(union, silhouette | bands), 'Edge channels do not union correctly'
    owner = mask('owner')
    # Final debug presentation can round a boundary by one display pixel.
    owner_support = np.asarray(Image.fromarray(owner).filter(ImageFilter.MaxFilter(3)))
    assert not (silhouette & ~owner_support).any(), 'Silhouette leaked beyond foreground boundary'
    # Integrated coverage also distinguishes subpixel widths with the same support.
    widths = ['zero-width', 'quarter', 'half', 'thin', 'thick', 'widest']
    coverage = [rgb(name)[:, :, 0].sum() for name in widths]
    assert coverage[0] == 0 and all(a < b for a, b in zip(coverage, coverage[1:])), coverage
    assert mask('thick').sum() > mask('thin').sum()*1.25, 'Width does not widen the line'
    assert not mask('equal-bands').any(), 'Equivalent palette bands must not generate lines'
    assert not mask('overlap-bands').any(), 'Volume ownership boundary must not generate lines'
    region = rgb('equal-regions')
    colors = np.unique(region[region.max(axis=2)>8], axis=0)
    assert len(colors) == 1, ('Equal styles have different region labels', colors.tolist())
    owners = rgb('overlap-owner')
    assert len(np.unique(owners[owners.max(axis=2)>8], axis=0)) >= 2, 'Overlap fixture has no second owner'
    # All changed normal-output pixels must be supported by an outline. Color
    # grading and scene shading are invariant under this independently enabled pass.
    changed = np.abs(base-rgb('outlined')).max(axis=2) > 1
    assert changed.sum() > 300
    edge_support = np.asarray(Image.fromarray(union).filter(ImageFilter.MaxFilter(3)))
    assert not (changed & ~edge_support).any(), 'Composite changed non-edge pixels'
    assert np.abs(rgb('outlined')-rgb('restored')).max() <= 1, 'Overlap cleanup did not restore output'
    assert np.array_equal(rgb('old-debug-on'), rgb('old-debug-off')), 'Outline contaminated an existing debug view'
    assert rgb('resized-mask').shape == (450,800,3)
    assert mask('resized-mask').sum() > 100
    # Perspective plane interior far from objects/sky: slope must not become an edge.
    assert not silhouette[360:480, 250:750].any(), 'Continuous ground slope produced outlines'
    assert mask('tsr-mask').sum() > 100, 'TSR path did not produce a mask'
    print(folder.name, 'PASS', {'silhouette_pixels':int(silhouette.sum()), 'band_pixels':int(bands.sum()),
          'thin_pixels':int(mask('thin').sum()), 'thick_pixels':int(mask('thick').sum()),
          'changed_pixels':int(changed.sum()), 'disabled_max_error':int(np.abs(base-rgb('disabled')).max())})

if __name__ == '__main__':
    parser=argparse.ArgumentParser()
    parser.add_argument('folders', type=Path, nargs='+')
    for folder in parser.parse_args().folders: check(folder)
