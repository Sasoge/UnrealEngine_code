"""Compare matched batch/legacy captures and aggregate leaf GPU timings by phase."""
import argparse
import json
import re
from pathlib import Path
import numpy as np
from PIL import Image

parser=argparse.ArgumentParser()
parser.add_argument('log',type=Path)
parser.add_argument('--images',type=Path)
args=parser.parse_args()
phases={}
phase=None
graphics=True
for line in args.log.read_text(encoding='utf-8-sig').splitlines():
    if 'GPU Profile for Frame ' in line:
        graphics='- Graphics ' in line
    if 'OUTLINE_TEMPORAL_PHASE: ' in line:
        phase=line.split('OUTLINE_TEMPORAL_PHASE: ')[1]
        phases[phase]={'profile_samples':0,'shade_ms':0,'shade_draws':0,'ao_ms':0,'ao_stages':0}
    if phase is None or not graphics: continue
    times=re.findall(r'([0-9.]+) ms',line)
    if not times: continue
    # ProfileGPU can report both the explicit test draw and the Slate draw.
    # Normalize all leaf sums by the number of complete post-process captures.
    if re.search(r'\bPostProcessing\s*[┃|]',line):
        phases[phase]['profile_samples']+=1
    if 'DeferredToonVolumes ' in line:
        phases[phase]['shade_ms']+=float(times[0])
        phases[phase]['shade_draws']+=1
    if 'DeferredToon AO Stage ' in line:
        phases[phase]['ao_ms']+=float(times[0])
        phases[phase]['ao_stages']+=1
for data in phases.values():
    samples=data['profile_samples']
    if samples:
        for key in ('shade_ms','shade_draws','ao_ms','ao_stages'):
            data[key]/=samples
result={'per_view_phases':phases}
if args.images:
    result['pairs']={}
    for a in sorted(args.images.glob('*.png')):
        token=next((t for t in ('batch0','share0','cull0') if t in a.name),None)
        if token is None: continue
        b=a.with_name(a.name.replace(token,token[:-1]+'1'))
        if not b.exists(): continue
        x=np.array(Image.open(a).convert('RGB'),dtype=float)
        y=np.array(Image.open(b).convert('RGB'),dtype=float)
        d=np.abs(x-y)
        result['pairs'][a.stem]={'mean_8bit_error':float(d.mean()),'p99':float(np.quantile(d,.99)),
            'max':float(d.max()),'pixels_over_8':float((d.max(axis=2)>8).mean())}
print(json.dumps(result,indent=2))
