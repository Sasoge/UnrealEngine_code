"""Assertions on actual rendered coverage; report active-edge rather than whole-frame noise."""
from pathlib import Path
import argparse
import json
import numpy as np
from PIL import Image, ImageFilter

def check(folder, temporal_only=False):
    def rgb(name):
        return np.asarray(Image.open(folder/(name+'-000.png')).convert('RGB'),dtype=np.float32)/255
    def gray(name): return rgb(name).max(2)
    aa='taa' if (folder/'taa-w1-static-000.png').exists() else 'tsr'
    report={}
    for scale in (() if temporal_only else (100,67,50)):
        base=rgb(f'{scale}-base')
        # Separate ordinary temporal frames retain scene-color stochastic quantization.
        # Check the exact empty payload, plus a bounded scene-image difference.
        assert not gray(f'{scale}-zero-mask').any(), ('nonzero empty payload',scale)
        zero_error=np.abs(base-rgb(f'{scale}-zero')).max(2)
        assert np.quantile(zero_error,.999)<.02 and zero_error.mean()<.002, ('zero opacity',scale)
        widths=[]
        for w in (1,2,3):
            tag=f'{scale}-w{w}'
            coverage=gray(tag+'-mask'); ink=rgb(tag+'-ink')
            internal=gray(tag+'-internal')
            assert (internal>.05).sum()>80, ('missing internal lines',tag)
            assert (coverage>.05).sum()>300, ('missing outlines',tag)
            # Premultiplied black compositing should agree with the displayed mask.
            error=np.abs(ink-base*(1-coverage[...,None])).max(2)
            assert np.quantile(error,.999)<.02, ('mask/composite disagreement',tag,float(error.max()))
            core=coverage>.995
            if core.any(): assert np.quantile(ink[core].max(1),.99)<.02, ('non-black core',tag)
            widths.append(float(coverage.sum()))
            report[tag]={'coverage_sum':float(coverage.sum()),'internal_pixels':int((internal>.05).sum()),
                         'solid_core_pixels':int(core.sum()),'composite_error_p999':float(np.quantile(error,.999))}
        assert widths[0]<widths[1]<widths[2], ('width order',scale,widths)
    if not temporal_only:
        exposure=gray('exposure-one')
        for name in ('exposure-quarter','exposure-four','exposure-restored'):
            error=abs(gray(name)-exposure)
            assert np.quantile(error,.999)<.01, ('exposure leaked into coverage',name,float(error.max()))
    def frames(name, count=24):
        paths=sorted(folder.glob(name+'-*.png'))
        assert len(paths)==count,(name,len(paths))
        return np.stack([np.asarray(Image.open(p).convert('RGB'),dtype=np.float32).max(2)/255 for p in paths])
    for w in (1,2):
        tag=f'{aa}-w{w}'
        a=frames(tag+'-static')
        support=a.max(0)>.025
        assert support.sum()>300,('empty temporal fixture',tag)
        delta=abs(np.diff(a,axis=0))[:,support]
        assert delta.mean()<.05, ('excessive static coverage change',tag,float(delta.mean()))
        stop=frames(tag+'-stop')
        settled=stop[-8:].max(0)>.025
        settled=np.asarray(Image.fromarray(settled).filter(ImageFilter.MaxFilter(3)))
        trails=float((stop[8:,~settled]>.1).mean())
        assert trails<.002,('persistent trails',tag,trails)
        moving=frames(tag+'-moving')
        assert all((f>.025).sum()>300 for f in moving),('moving mask disappeared',tag)
        report[tag]={'static_active_delta':float(delta.mean()),'static_active_p95':float(np.quantile(delta,.95)),
                     'active_pixels':int(support.sum()),'stop_trail_fraction':trails}
    if aa=='taa' and (folder/'taa-slide-move-000.png').exists():
        slide=frames('taa-slide-move')
        stopped=frames('taa-slide-stop')
        # Compare the same camera pose against an independent post-cut reference.
        ref=frames('taa-slide-reference',4).max(0)
        support=np.asarray(Image.fromarray(ref>.025).filter(ImageFilter.MaxFilter(9)))
        assert (ref>.1).sum()>300 and (slide[0,~support]>.1).sum()>300, 'missing translation'
        samples=np.concatenate([slide[-1:],stopped[:8]])
        assert all((frame[support]>.1).sum() > .7*(ref>.1).sum() for frame in samples), 'lost valid ink'
        ghosts=(samples[:,~support]>.1).sum(1)
        assert ghosts.max()<100, ('disocclusion trails',ghosts.tolist())
        report['taa-slide']={'unsupported_pixels':ghosts.tolist()}
    (folder/'metrics.json').write_text(json.dumps(report,indent=2),encoding='utf-8')
    print(json.dumps(report,indent=2))
    print('PASS: local temporal regression' if temporal_only else
          f'PASS: main {aa.upper()} ink coverage, thin internal lines, black cores and local temporal regression')

if __name__=='__main__':
    p=argparse.ArgumentParser();p.add_argument('folder',type=Path);p.add_argument('--temporal-only',action='store_true')
    args=p.parse_args();check(args.folder,args.temporal_only)
