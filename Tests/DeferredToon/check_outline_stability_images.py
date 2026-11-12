"""Compare real-jitter sequences against the preceding renderer revision."""
from pathlib import Path
import argparse
import numpy as np
from PIL import Image

def frames(folder, name):
    files=sorted(folder.glob(name+'-*.png'))
    assert len(files)>=24,(folder,name,'incomplete sequence')
    return np.stack([np.asarray(Image.open(f).convert('RGB'),dtype=np.float32).max(2)/255 for f in files])

def stats(a):
    return float(abs(np.diff(a,axis=0)).mean()),float((a>.1).mean()),float((a>.98).mean())

def check(candidate, baseline):
    for scale in (100,67,50):
        old_static,_,_=stats(frames(baseline,f'{scale}-static-on'))
        new_static,coverage,cores=stats(frames(candidate,f'{scale}-static-on'))
        raw,raw_coverage,_=stats(frames(candidate,f'{scale}-static-off'))
        assert new_static<old_static*.75,(scale,'static improvement too small',old_static,new_static)
        assert new_static<raw*.75,(scale,'dedicated history ineffective',raw,new_static)
        assert .65<coverage/raw_coverage<1.55,(scale,'line erased or spread',coverage/raw_coverage)
        assert cores>coverage*.1,(scale,'ink lost its opaque core',cores,coverage)
        old_moving,_,_=stats(frames(baseline,f'{scale}-moving-on'))
        new_moving,moving_coverage,_=stats(frames(candidate,f'{scale}-moving-on'))
        _,moving_raw,_=stats(frames(candidate,f'{scale}-moving-off'))
        # Actual camera motion is included in this metric. It is a regression
        # guard, not an estimate of pure jitter or a measurement of ghost trails.
        assert new_moving<old_moving*1.1,(scale,'moving sequence regressed',old_moving,new_moving)
        assert .65<moving_coverage/moving_raw<1.55,(scale,'moving coverage changed excessively')
        print(scale,{'static_old':old_static,'static_new':new_static,'reduction':1-new_static/old_static,
                     'moving_old':old_moving,'moving_new':new_moving,'coverage_ratio':coverage/raw_coverage})
    print(candidate.name,'PASS')

if __name__=='__main__':
    parser=argparse.ArgumentParser();parser.add_argument('candidate',type=Path);parser.add_argument('baseline',type=Path)
    args=parser.parse_args();check(args.candidate,args.baseline)
