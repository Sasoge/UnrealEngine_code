"""Check AO coverage parity or per-ViewFamily GPU timings, never total FPS."""
import argparse
import json
import re
import statistics
from pathlib import Path
import numpy as np
from PIL import Image

p=argparse.ArgumentParser()
p.add_argument('path',type=Path,help='Capture directory, or performance log with --perf')
p.add_argument('--control',type=Path)
p.add_argument('--perf',action='store_true')
args=p.parse_args()
if not args.perf and (args.path / 'detail-preview-1.png').exists():
    def image(name):
        with Image.open(args.path / (name + '-1.png')) as im:
            return np.asarray(im.convert('RGB'), dtype=np.int16)
    near, mixed, far = (image(n) for n in ('all-near', 'mixed', 'all-far'))
    assert np.array_equal(far, image('strength-zero')), 'All-far must neutralize hard AO'
    red, green, blue = image('detail-preview').transpose(2, 0, 1)
    different = np.any(near != far, axis=2)
    for name, expected, mask in (
        ('near', near, (green > red + 40) & (blue > red + 40)),
        ('far', far, (red > blue + 40) & (red > green + 20)),
    ):
        assert (mask & different).sum() > 100, 'Empty ' + name + ' control'
        assert np.array_equal(mixed[mask], expected[mask]), name
        print(f'{name}: {mask.sum()} pixels match; {(mask & different).sum()} have a visible AO difference')
elif not args.perf:
    root=args.path
    def read(path):return np.asarray(Image.open(path).convert('RGB')).astype(np.int16)
    result={}
    failures=[]
    for name in json.loads((root/'pairs.json').read_text()):
        a,b=(read(root/f'{name}-{i}.png') for i in (0,1))
        d=np.abs(a-b)
        result[name]=dict(maximum=int(d.max()),changed_pixels=int(np.any(d,axis=2).sum()))
        if args.control:
            errors=[np.abs(read(root/f'{name}-{i}.png')-read(args.control/f'{name}-{i}.png')) for i in (0,1)]
            result[name]['control_max']=max(int(d.max()) for d in errors)
            if result[name]['control_max']!=0:failures.append(name)
        elif d.any():failures.append(name)
    if (root/'disabled-1.png').exists():
        assert np.abs(read(root/'partial-1.png')-read(root/'disabled-1.png')).sum()>10000,'AO negative control had no effect'
        assert np.abs(read(root/'partial-1.png')-read(root/'two-regions-1.png')).sum()>10000,'Second shared-style region had no effect'
        diag=read(root/'debug-1.png')
        assert (diag<20).all(axis=2).sum()>100 and (diag>230).all(axis=2).sum()>100,'Empty AO diagnostic'
    (root/'comparison.json').write_text(json.dumps(result,indent=2))
    print(json.dumps(result,indent=2))
    assert not failures, 'Pixel equality failed: '+', '.join(failures)
else:
    log=args.path.read_text(encoding='utf-8-sig')
    assert 'AO_COVERAGE_PASS:' in log and 'AO_COVERAGE_FAILED:' not in log
    out=Path(re.search(r'AO_COVERAGE_OUTPUT: (.+)',log)[1].strip())
    phase=queue=current=None
    samples={}
    def flush():
        global current
        if current is not None and queue=='Graphics' and phase:
            samples.setdefault(phase,[]).append(current)
        current=None
    for line in log.splitlines():
        if 'AO_COVERAGE_PHASE: ' in line:
            flush();phase=line.split('AO_COVERAGE_PHASE: ')[1].strip()
        if 'GPU Profile for Frame ' in line:
            flush();m=re.search(r'- (Graphics|Compute|Copy) \d',line);queue=m[1] if m else None
        times=re.findall(r'([\d.]+) ms',line)
        if len(times)!=2 or '┃' not in line:continue
        name=line.split('┃')[-2].strip()
        if name=='SceneRender - ViewFamilies':flush();current={}
        if current is not None and name.startswith('DeferredToon AO Stage '):
            current[name]=current.get(name,0)+float(times[0])
    flush()
    expected={f'r{r}-{case}-{c}' for r in range(3) for case in ('partial','full') for c in (0,1)}
    assert set(samples)==expected,set(samples)
    medians={}
    for phase,frames in samples.items():
        assert len(frames)>=4 and all(len(f)==8 for f in frames),(phase,frames)
        medians[phase]={'total_ms':statistics.median(sum(f.values()) for f in frames),
            **{k:statistics.median(f[k] for f in frames) for k in frames[0]}}
    summary={f'{case}-{c}':{k:statistics.median(medians[f'r{r}-{case}-{c}'][k] for r in range(3)) for k in next(iter(medians.values()))}
        for case in ('partial','full') for c in (0,1)}
    (out/'timings.json').write_text(json.dumps(dict(summary=summary,medians=medians,samples=samples),indent=2))
    print(json.dumps(summary,indent=2))
