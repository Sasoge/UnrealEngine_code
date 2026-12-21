"""Guard the CPU packed row layout against mismatched shader reads."""
from pathlib import Path
import re
root=Path(__file__).resolve().parents[2]
cpu=(root/'Engine/Source/Runtime/Renderer/Private/PostProcess/DeferredToonVolumeBatch.inl').read_text()
gpu=(root/'Engine/Shaders/Private/DeferredToonVolumeBatch.ush').read_text()
renderer=(root/'Engine/Source/Runtime/Renderer/Private/PostProcess/PostProcessDeferredToonVolumes.cpp').read_text()
shader=(root/'Engine/Shaders/Private/PostProcessDeferredToonVolumes.usf').read_text()
# A palette change can increase the per-volume row count. Check every
# binding against the packed CPU layout, including the allocation sizes.
stride = int(re.search(r'TOON_PACK_END\((\d+)\)', cpu)[1])
assert f'ToonVolumeData, [MaxBatchVolumes * {stride}]' in renderer
cursor=0
for kind,name,offset,count in re.findall(r'TOON_PACK_(\w+)\((\w+), (\d+), (\d+)\)',cpu):
    offset,count=int(offset),int(count)
    assert offset==cursor,(name,offset,cursor)
    cursor+=count
    if name=='DebugView':
        assert '#define DebugView 0u' in gpu
        continue
    lines=[line for line in gpu.splitlines() if line.startswith('#define '+name+' ') or line.startswith(('float ToonRead_'+name+'(', 'uint ToonRead_'+name+'(', 'float4 ToonRead_'+name+'('))]
    assert len(lines)==1,(name,lines)
    offsets=re.findall(rf'ToonVolumeIndex\*{stride}\+(\d+)',lines[0])
    assert len(offsets)==(count if kind=='MATRIX' else 1),(name,offsets)
    assert offsets and all(int(x)==offset for x in offsets),(name,offset,offsets)
assert cursor==stride
assert f'float4 ToonVolumeData[{4*stride}]' in gpu
assert 'MaxBatchVolumes = 4' in renderer and 'VolumeIndex<4u' in shader
for name in ('ShadowTexture','ShadowColorVolume','ReflectionStateTexture',
             'ReflectionFilteredColorTexture','AOMaskTexture','AOMomentsTexture'):
    slots=set(map(int,re.findall(r'Texture(?:2D|3D) Batch'+name+r'_(\d+);',shader)))
    assert slots==set(range(4)),(name,slots)
print('PASS: all packed fields and the 4-volume capacity match')
