"""Aggregate each rendered ViewFamily separately; never sum GPU queues.

python analyze_city_layers.py LOG
Graphics/compute busy times overlap and must not be converted into game FPS.
"""
import argparse
import json
import re
import statistics
from pathlib import Path

parser = argparse.ArgumentParser()
parser.add_argument('log', type=Path)
args = parser.parse_args()
log = args.log.read_text(encoding='utf-8-sig')
assert 'CITY_LAYERS_PASS:' in log and 'CITY_LAYERS_FAILED:' not in log
out = Path(re.search(r'CITY_LAYERS_OUTPUT: (.+)', log)[1].strip())
phase = queue = None
current = None
samples = {}

def flush():
    global current
    if current and phase and queue in ('Graphics', 'Compute'):
        samples.setdefault(phase, {}).setdefault(queue, []).append(current)
    current = None

for line in log.splitlines():
    if 'CITY_LAYERS_PHASE: ' in line:
        flush(); phase = line.split('CITY_LAYERS_PHASE: ')[1].strip()
    if 'GPU Profile for Frame ' in line:
        flush()
        match = re.search(r'- (Graphics|Compute|Copy) \d', line)
        queue = match[1] if match else None
    times = re.findall(r'([\d.]+) ms', line)
    if len(times) != 2 or '┃' not in line: continue
    name = line.split('┃')[-2].strip()
    exclusive, inclusive = map(float, times)
    if name == 'SceneRender - ViewFamilies':
        flush(); current = {'scene_queue_ms':inclusive, 'events':{}}
    if current is None: continue
    # Names selected below are disjoint categories, except explicitly reported
    # parent totals (PostProcessing/TSR) which are never added to their children.
    if any(t in name for t in ('DeferredToon', 'PostProcessing', 'TemporalSuperResolution',
                              'LumenScreenProbeGather', 'LumenReflections', 'BasePass', 'ShadowDepths')):
        e = current['events'].setdefault(name, dict(exclusive_ms=0., inclusive_ms=0., count=0))
        e['exclusive_ms'] += exclusive; e['inclusive_ms'] += inclusive; e['count'] += 1
flush()

medians = {}
for key, queues in samples.items():
    medians[key] = {}
    for q, frames in queues.items():
        def value(f, category):
            events = f['events']
            if category == 'ao_ms': return sum(e['exclusive_ms'] for n,e in events.items() if n.startswith('DeferredToon AO Stage '))
            if category == 'ao_cleanup_ms': return sum(e['exclusive_ms'] for n,e in events.items() if n.startswith(('DeferredToon AO Stage 3 ', 'DeferredToon AO Stage 4 ')))
            if category == 'reflection_ms': return sum(e['exclusive_ms'] for n,e in events.items() if n == 'DeferredToon Reflection Stabilization')
            if category == 'shading_ms': return sum(e['exclusive_ms'] for n,e in events.items() if n.startswith('DeferredToonVolumes '))
            if category == 'outline_ms': return sum(e['exclusive_ms'] for n,e in events.items() if n.startswith('DeferredToon Outline ') or n == 'DeferredToon FinalInk')
            if category == 'toon_named_ms': return sum(e['exclusive_ms'] for n,e in events.items() if 'DeferredToon' in n)
            if category == 'tsr_ms': return sum(e['inclusive_ms'] for n,e in events.items() if n.startswith('TemporalSuperResolution('))
            if category == 'lumen_gi_ms': return sum(e['inclusive_ms'] for n,e in events.items() if n == 'LumenScreenProbeGather')
            if category == 'lumen_reflection_ms': return sum(e['inclusive_ms'] for n,e in events.items() if n == 'LumenReflections')
            if category == 'post_ms': return sum(e['inclusive_ms'] for n,e in events.items() if n == 'PostProcessing')
            return f[category]
        medians[key][q] = {'samples':len(frames), **{k:statistics.median(value(f,k) for f in frames) for k in
            ('scene_queue_ms','ao_ms','ao_cleanup_ms','reflection_ms','shading_ms','outline_ms','toon_named_ms','tsr_ms','lumen_gi_ms','lumen_reflection_ms','post_ms')}}
detail = 'r0-view-near' in medians
if detail:
    # The debug view bypasses shading. Inspect its colored coverage separately
    # from GPU samples of the ordinary composed output.
    from PIL import Image
    import numpy as np
    coverage = {}
    for name in ('view-near', 'hold-near', 'cross-far', 'hold-far', 'return-near'):
        with Image.open(out / (name + '.png')) as image:
            red, green, blue = np.asarray(image.convert('RGB'), dtype=np.int16).transpose(2, 0, 1)
        near = (green > red + 40) & (blue > red + 40)
        far = (red > blue + 40) & (red > green + 20)
        coverage[name] = {'near_fraction': float(near.mean()), 'far_fraction': float(far.mean())}
        assert far.mean() > .01, (name, coverage[name])
        if name in ('cross-far', 'hold-far'):
            assert near.mean() < .001, (name, coverage[name])
        else:
            assert near.mean() > .001, (name, coverage[name])
        del medians['r0-' + name]
    (out / 'distance-coverage.json').write_text(json.dumps(coverage, indent=2))
cases = sorted({p.split('-',1)[1] for p in medians})
assert set(cases) in ({'baseline','no-ao','native-reflection','no-outline','volumes-off'},
                      {'reference','ao-region','reflection-tiles','optimized'},
                      {'reference','ao-region'}, {'all-near','mixed','all-far'}), cases
assert set(medians) == {f'r{r}-{c}' for r in range(3) for c in cases}, list(medians)
for phase, queues in medians.items():
    assert set(queues) == {'Graphics','Compute'}, phase
    assert all(q['samples'] >= 4 for q in queues.values()), phase
    g = queues['Graphics']
    if detail:
        assert (g['ao_ms'] == 0) == phase.endswith('all-far'), phase
        assert g['shading_ms'] > 0, phase
        continue
    for category, absent in [('ao_ms', ('no-ao','volumes-off')), ('reflection_ms', ('native-reflection','volumes-off')),
                             ('outline_ms', ('no-outline','volumes-off'))]:
        case = phase.split('-',1)[1]
        assert (g[category] == 0) == (case in absent), (phase, category, g[category])
summary = {c:{q:{k:statistics.median(medians[p][q][k] for p in medians if p.endswith('-'+c))
                 for k in medians[next(p for p in medians if p.endswith('-'+c))][q] if k != 'samples'}
             for q in ('Graphics','Compute')} for c in cases}
(out/'layer-timings.json').write_text(json.dumps(dict(summary=summary, per_repeat=medians, samples=samples),indent=2),encoding='utf-8')
print(json.dumps(summary, indent=2))
