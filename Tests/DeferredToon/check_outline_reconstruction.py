"""Check exposure-independent masks and reject lingering disocclusion trails."""
from pathlib import Path
import argparse
import numpy as np
from PIL import Image

def check(folder):
    def frames(name):
        files=sorted(folder.glob(name+'-*.png'))
        assert files, ('missing captures',name)
        return np.stack([np.asarray(Image.open(f).convert('RGB'),dtype=np.float32).max(2)/255 for f in files])
    original=frames('mask-one')[0]
    assert (original>.05).sum()>500,'empty mask'
    for name in ('mask-quarter','mask-four','mask-restored'):
        delta=abs(frames(name)[0]-original)
        assert delta.mean()<.0002 and (delta>.02).mean()<.002,(name,'mask changed with exposure',delta.mean())
    recovered=frames('cut'); settled=frames('settled')
    assert len(recovered)==24 and len(settled)==24
    reference=settled.mean(0)
    # Residual movement includes real jitter. Old-location strokes must not
    # survive in pixels consistently outside the settled line support.
    empty=settled.max(0)<.02
    trails=(recovered[8:,empty]>.1).mean()
    assert trails<.002,('disocclusion trails survived after eight samples',trails)
    late_delta=float(abs(recovered[-8:].mean(0)-reference).mean())
    assert late_delta<.004,('stop did not converge',late_delta)
    print(folder.name,'PASS',{'late_stop_error':late_delta,'trail_fraction':float(trails)})

if __name__=='__main__':
    p=argparse.ArgumentParser();p.add_argument('folder',type=Path)
    check(p.parse_args().folder)
