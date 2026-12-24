"""Spatial SkyLight filter regression on Level_Day. Use normal PIE for history tests."""
from pathlib import Path
import sys
import cv2
import numpy as np
from PIL import Image
root=Path(sys.argv[1])
def image(name): return np.asarray(Image.open(root/(name+'.png')).convert('RGB'),dtype=np.float32)
def mask(name):
    a=image(name).mean(2)
    assert ((a>5)&(a<250)).mean()<.001,'Soft transitions introduced'
    return (a<127).astype(np.uint8)
def metrics(m):
    _,_,stats,_=cv2.connectedComponentsWithStats(m,8)
    perimeter=int((m[1:]!=m[:-1]).sum()+(m[:,1:]!=m[:,:-1]).sum())
    return int((stats[1:,cv2.CC_STAT_AREA]<=8).sum()),perimeter,int(m.sum())
provider=image('provider')
assert ((provider[:,:,0]>180)&(provider[:,:,1]>30)&(provider[:,:,2]<30)).mean()>.5, 'Expected dynamic SkyLight'
results={}
for method in ['raw','filtered','clean']:
    ms=[mask(f'p0-{method}-{i}') for i in range(5)]
    area=float(np.mean([m.sum() for m in ms]))
    change=float(np.mean([np.count_nonzero(a!=b) for a,b in zip(ms,ms[1:])]))
    assert 0 < area < ms[0].size, 'Missing AO signal'
    results[method]=(metrics(ms[0]),area,change,change/area)
    print(method,results[method])
_,_,change,relative=results['raw']
_,_,new_change,new_relative=results['clean']
# A deterministic input must stay deterministic. Use verify_ao_temporal_editor for motion.
if change == 0:
    assert new_change == 0, 'Filter introduced static shimmer'
else:
    assert new_change<change*.6,'Insufficient reduction in sampled mask changes'
    assert new_relative<relative*.8,'Improvement only from removing dark area'
for pose in range(3):
    suffix='-0' if pose==0 else ''
    raw=mask(f'p{pose}-raw{suffix}')
    clean=mask(f'p{pose}-clean{suffix}')
    a=metrics(raw)
    b=metrics(clean)
    assert 0 < b[2] < a[2], 'Empty or expanded SkyLight mask'
    assert b[0]<a[0]*(.4 if pose==0 else .5),'Too many isolated tiny features'
    assert b[1]/np.sqrt(b[2]) < (.75 if pose==0 else .8)*a[1]/np.sqrt(a[2]), 'Rough boundary'
    # SkyLight input includes many 1-2 px fragments. Count the retained interiors
    # and check registration instead of rewarding a similarly sized misplaced blob.
    core=cv2.erode(raw,np.ones((3,3),np.uint8))
    assert core.sum()>20, 'Fixture lacks measurable contact interiors'
    retained=(core & clean).sum()/core.sum()
    overlap=(raw & clean).sum()/clean.sum()
    print('pose',pose,'area ratio',b[2]/a[2],'core retained',retained,'overlap',overlap)
    assert retained>.5, 'Lost most contact interiors'
    assert overlap>.9, 'Filtered mask moved outside the original contacts'
# The pinned wall interior is planar despite material detail.
support=image('support')[50:150,100:350].mean()/255
print('planar wall support',float(support))
assert support>.9,'Planar wall lost its filtering neighborhood'
assert image('tsr').shape==image('restored').shape
mask('restored')
print('AO_CITY_IMAGE_PASS')
