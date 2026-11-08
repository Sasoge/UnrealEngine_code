"""Validate rendered material AO values, threshold boundaries and layer composition."""
import argparse
from pathlib import Path
import numpy as np
from PIL import Image

def check(root):
    def load(name):
        return np.asarray(Image.open(root / (name + '.png')).convert('RGB'), dtype=float)

    emission = load('emission')
    red = (np.abs(emission - np.array([.2, .06, .02]) * 255).max(axis=2) < 1.5)
    green = (np.abs(emission - np.array([.03, .3, .06]) * 255).max(axis=2) < 1.5)
    # Drop silhouette pixels; this tests authored input and composition, not raster AA.
    for mask in (red, green):
        original = mask.copy()
        for y, x in [(0,1),(0,-1),(1,0),(-1,0)]:
            mask &= np.roll(original, (y,x), axis=(0,1))
    assert red.sum() > 100 and green.sum() > 100, (red.sum(), green.sum())
    selected = red | green

    def near(actual, expected, label, tolerance=1.5):
        error = np.abs(actual - expected).mean()
        assert error < tolerance, (label, error)
        return error

    assert load('valid')[selected].min() >= 254
    for name, value in [('raw-quarter',.25),('raw-zero',0),('raw-half',.5),('raw-one',1),('raw-unconnected',1)]:
        near(load(name)[red], value*255, name)
        near(load(name)[green], .5*255, name+' cube')
    raw = load('raw-quarter')
    for name in ['raw-local','raw-sky','raw-no-sky','raw-exposure','masked-on']:
        near(load(name)[selected], raw[selected], name)
    # Gray material input must not alter the grading when the added layer is disabled.
    base = load('disabled')
    near(base[selected], np.array([.4,.2,.1])*255, 'isolated diffuse')
    near(load('zero-strength')[selected], base[selected], 'zero strength')
    for mask, ao in [(red,.25),(green,.5)]:
        near(load('gray')[mask], base[mask]*ao, 'gray '+str(ao))
        near(load('gray-half-strength')[mask], base[mask]*(.5+.5*ao), 'half strength '+str(ao))
    assert load('hard-mask')[red].max() <= 1
    assert load('hard-mask')[green].min() >= 254, 'equality must be unoccluded'
    assert load('threshold-equality')[selected].min() >= 254
    assert load('hard')[red].max() <= 1
    near(load('hard')[green], base[green], 'hard equality output')
    near(load('hard-half-strength')[red], base[red]*.5, 'binary half strength')
    assert load('unlit-valid')[red].max() <= 1, 'unlit should not be material AO receiver'
    near(load('unlit-emission')[red], emission[red], 'unlit emission preserved')
    # Masked-off fragments may reveal another valid material. Coverage alone does
    # not identify the foreground, so discard behavior is checked by the emissive suite.
    near(load('masked-on')[red], 255*.25, 'masked input')
    before, after = load('emission-output-before'), load('emission-output-after')
    # Composition clips extracted emission to the native residual budget. In the
    # no-sky fixture this is not necessarily equal to raw emission. Compare the
    # same native budget with only artistic material AO toggled.
    assert before[selected].mean() > 3, 'emission fixture must contribute visible light'
    near(after[selected], before[selected], 'AO excludes emission')
    assert load('gi-valid')[selected].min() >= 254, 'native indirect fixture unavailable'
    assert load('gi-raw')[selected].mean() > 1, 'native indirect must be nonzero'
    near(load('gi-implicit')[selected], load('gi-explicit')[selected], 'independent indirect toggle')
    print(f'Material AO: PASS; sphere={red.sum()}, cube={green.sum()} pixels; raw, local/global debug, '
          'GI independence, exposure, gray/hard strengths and emission exclusion verified')

if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('root', type=Path)
    check(parser.parse_args().root)
