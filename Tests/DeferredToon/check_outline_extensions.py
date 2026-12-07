"""Check rendered layer gates and ordinary-frame outline history, not shader text."""
from pathlib import Path
import argparse
import numpy as np
from PIL import Image, ImageFilter

def image(p):return np.asarray(Image.open(p).convert('RGB'),dtype=np.float32)
def layers(p):
    a=lambda n:image(p/(n+'.png'))
    mask=lambda n:a(n).max(2)>8
    positive=['highlight','texture','material','ao','indirect','reflection']
    counts={n:int(mask(n).sum()) for n in positive}
    assert all(v>50 for v in counts.values()), counts
    for n in ['highlight-zero','highlight-native','texture-zero','material-zero','ao-zero','indirect-zero','indirect-equal','reflection-zero','reflection-native','sources-off']:
        assert not mask(n).any(),('Inactive layer produced lines',n)
    assert np.array_equal(a('material'), a('material-native-highlight')), 'Specular edges changed material AO ink'
    changed=abs(a('normal-on')-a('normal-off')).max(2)>1
    support=np.asarray(Image.fromarray(mask('combined')).filter(ImageFilter.MaxFilter(3)))
    # Native sky integration can change a few pixels between captures. The pure
    # constant-light baseline independently requires exact off/opacity-zero output.
    assert (changed & ~support).sum()<changed.size*.002
    assert changed.sum()>1000
    for n in ['disabled','opacity-zero']:
        err=abs(a(n)-a('normal-off'))
        assert err.mean()<.02 and (err.max(2)>1).mean()<.002,(n,float(err.mean()))
    print(p.name,'PASS layer gates',counts)

def temporal(p):
    def frames(prefix):
        files=sorted(p.glob(prefix+'-*.png'));assert files,prefix
        return np.stack([image(f).max(2)/255 for f in files])
    for n in ['history','recovered','settings-recovered','moving-history','tsr-history']:
        assert (frames(n)>.1).mean()>.02,(n,'history never accepted')
    for n in ['cut','settings-reset']:
        assert frames(n).max()==0,(n,'stale history accepted')
    off,on=frames('static-off'),frames('static-on')
    assert (on>.03).sum()>100
    off_delta=float(abs(np.diff(off,axis=0)).mean())
    on_delta=float(abs(np.diff(on,axis=0)).mean())
    assert on_delta<=off_delta*1.1+.0002,(off_delta,on_delta)
    # During real camera movement, both the current edge support and coverage
    # legitimately move. Check that stabilization did not erase or spread lines.
    a,b=frames('moving-off'),frames('moving-on')
    ratio=(b>.03).sum()/max((a>.03).sum(),1)
    assert .7<ratio<1.6,ratio
    assert (frames('tsr-moving')>.03).sum()>100
    print(p.name,'PASS history',{'static_off_delta':off_delta,'static_on_delta':on_delta,'moving_coverage_ratio':float(ratio)})

if __name__=='__main__':
    parser=argparse.ArgumentParser();parser.add_argument('kind',choices=['layers','temporal']);parser.add_argument('folders',type=Path,nargs='+')
    args=parser.parse_args()
    for folder in args.folders:globals()[args.kind](folder)
