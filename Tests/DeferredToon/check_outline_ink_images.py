"""Validate actual final-output black cores, fringe and resolution footprint."""
import argparse
from pathlib import Path
import numpy as np
from PIL import Image

def check(folder):
    def rgb(name):
        return np.asarray(Image.open(folder/(name+'-000.png')).convert('RGB'),dtype=np.int16)
    counts=[]
    for scale in (100,67,50):
        base=rgb(f'{scale}-base')
        for suffix in ('ink','stable'):
            normal=rgb(f'{scale}-{suffix}')
            mask=rgb(f'{scale}-'+('mask' if suffix=='ink' else 'stable-mask')).max(2)
            # Raw coverage excludes box feather/blend weight. View 124 encodes
            # LabelColor(owner) * weight. This fixture has only owner 1, whose
            # full-weight display RGB is (177,129,205), without a transfer curve.
            owner=rgb(f'{scale}-owner')
            full_weight=(abs(owner-np.array([177,129,205])).max(2)<=1)
            core=(mask>=254) & full_weight & (base.min(2)>12)
            assert core.sum()>200,(scale,suffix,'no solid core',int(core.sum()))
            black=normal.max(2)<=1
            assert black[core].mean()>.99,(scale,suffix,'core is gray',float(black[core].mean()))
            assert (black & (base.min(2)>12)).sum()>200
            fringe=(mask>1)&(mask<254)
            assert fringe.sum()>50,'antialias fringe disappeared'
            if suffix=='ink':counts.append(int((mask>8).sum()))
        print(scale,'black core and AA fringe PASS')
    assert max(counts)/min(counts)<1.8,('line footprint depends excessively on input resolution',counts)
    assert (rgb('thick').max(2)>8).sum()>(rgb('thin').max(2)>8).sum()*1.2
    delta=abs(rgb('zero')-rgb('50-base'))
    assert delta.mean()<.2 and (delta.max(2)>3).mean()<.005,('zero opacity changes scene',float(delta.mean()))
    def frames(prefix):
        files=sorted(folder.glob(prefix+'-*.png'))
        assert len(files)>=8,('missing temporal frames',prefix)
        return np.stack([np.asarray(Image.open(f).convert('RGB'),dtype=np.float32).max(2)/255 for f in files])
    off,on=frames('tsr-static-off'),frames('tsr-static-on')
    off_delta=float(abs(np.diff(off,axis=0)).mean())
    on_delta=float(abs(np.diff(on,axis=0)).mean())
    assert on_delta<=off_delta*1.1+.0002,('history increased static jitter',off_delta,on_delta)
    assert ((frames('moving-mask')>.03).sum(axis=(1,2))>100).all(),'moving outlines disappeared'
    print(folder.name,'PASS',{'coverage_100_67_50':counts,'static_off_delta':off_delta,'static_on_delta':on_delta})

if __name__=='__main__':
    parser=argparse.ArgumentParser();parser.add_argument('folder',type=Path)
    check(parser.parse_args().folder)
