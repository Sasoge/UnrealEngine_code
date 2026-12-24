"""Assert history owner continuity and compatibility resets from real PIE draws.

Usage: python check_region_history_log.py LOG
CPU acceptance is necessary, not sufficient, for per-pixel reprojection reuse.
"""
import argparse
import json
import re
from pathlib import Path

p = argparse.ArgumentParser()
p.add_argument('log', type=Path)
a = p.parse_args()
log = a.log.read_text(encoding='utf-8-sig')
assert 'REGION_HISTORY_PASS:' in log and 'REGION_HISTORY_FAILED:' not in log, 'Fixture failed'
assert 'Fatal error' not in log and 'LogPython: Error:' not in log, 'Runtime error'
assert 'Failed to find console variable' not in log, 'Invalid test console variable'
out = Path(re.search(r'REGION_HISTORY_OUTPUT: (.+)', log)[1].strip())
if not out.is_absolute():
    out = (Path(__file__).resolve().parents[2] / 'Engine/Binaries/Win64' / out).resolve()
phases = {}
current = None
pattern = re.compile(r'LogDeferredToonHistory: Verbose: (AO|Reflection) region=(\d) previous=(\d) valid=(\d) representative=(.+)')


def frame_number(line):
    match = re.search(r'\[\s*(\d+)\]Log(?:Python|DeferredToonHistory):', line)
    if not match:
        raise ValueError(f'Missing Unreal frame number: {line}')
    return int(match[1])


for line in log.splitlines():
    if 'REGION_HISTORY_PHASE: ' in line:
        current = line.split('REGION_HISTORY_PHASE: ', 1)[1].strip()
        phases[current] = {'expected': None, 'records': [], 'start': frame_number(line)}
    if current and 'REGION_HISTORY_EXPECT: ' in line:
        phases[current]['expected'] = json.loads(line.split('REGION_HISTORY_EXPECT: ', 1)[1])
    m = pattern.search(line)
    if current and m:
        phases[current]['records'].append(dict(frame=frame_number(line), kind=m[1], region=int(m[2]), previous=int(m[3]), valid=int(m[4]), representative=m[5]))
    if 'REGION_HISTORY_PASS:' in line: current = None

results = {}
errors = []
for name, phase in phases.items():
    expected = phase['expected']
    assert expected, name
    result = {}
    for kind in ('AO', 'Reflection'):
        mode = expected[kind]
        rows = [r for r in phase['records'] if r['kind'] == kind and
                (not expected['representative'] or r['representative'] == expected['representative']) and r['region'] == expected['region']]
        pairs = [(r['previous'], r['valid']) for r in rows]
        result[kind] = dict(count=len(rows), first=pairs[:4], last=pairs[-3:], invalid=sum(not r['valid'] for r in rows))
        # Render-thread work already queued at the phase boundary can finish
        # after the marker. PIE may draw twice in the same engine frame.
        # Reject any new work past the first two frames of the 12-frame phase.
        # UE log prefixes wrap at frame 1000.
        if mode == 'absent':
            if any((r['frame'] - phase['start']) % 1000 >= 2 for r in rows):
                errors.append((name, kind, 'history still scheduled while disabled'))
            continue
        if len(rows) < 6: errors.append((name, kind, 'too few real rendered frames')); continue
        if any(not r['valid'] for r in rows[-3:]): errors.append((name, kind, 'did not recover'))
        if mode == 'keep' and any(not r['valid'] for r in rows): errors.append((name, kind, 'unexpected reset'))
        if mode == 'reset' and not any(not r['valid'] for r in rows): errors.append((name, kind, 'missing reset'))
    results[name] = result
(out / 'history-check.json').write_text(json.dumps(dict(results=results, errors=errors), indent=2), encoding='utf-8')
for name, result in results.items():
    print(name, ' / '.join(f"{k}: {v['count']} draws, {v['invalid']} resets, first={v['first'][:2]}" for k,v in result.items()))
assert not errors, errors
required = {'compatible-style', 'compatible-style-return', 'ao-unshared', 'ao-shared',
            'reflection-unshared', 'reflection-shared'}
native_gi = phases['initial']['expected']['AO'] == 'absent'
if not native_gi:
    required.update({'ao-filter-change', 'ao-filter-restore'})
assert required <= results.keys(), required - results.keys()
assert len(results) == (26 if native_gi else 28), len(results)
print(f'PASS: {len(results)} history transition phases; CPU acceptance/reset only')
