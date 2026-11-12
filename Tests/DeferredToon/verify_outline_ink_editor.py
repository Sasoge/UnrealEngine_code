"""Ordinary PIE captures of final display-space ink at real TSR input scales.

Reuses the transient fixture and screenshot scheduler; never saves user assets.
Run as -ExecutePythonScript=... -d3d11 -sm5 or -d3d12 -sm6.
"""
from pathlib import Path
import time

base = Path(__file__).with_name('verify_outline_temporal_editor.py')
exec(compile(base.read_text(encoding='utf-8-sig'), str(base), 'exec'), globals())
out = Path(unreal.Paths.project_saved_dir()) / ('Automation/ToonOutlineInk-' + platform + '-' + time.strftime('%H%M%S'))
out.mkdir(parents=True, exist_ok=True)
unreal.log('OUTLINE_INK_OUTPUT: ' + str(out))

def ink(enabled=True, width=2, opacity=1):
    for volume in game_volumes:
        volume.set_outline_settings(enabled, unreal.LinearColor(0,0,0,1), width, opacity, True, True, .02)

def setup(scale):
    # Normal and mask captures must use the same primary sample locations.
    # Movement/history cases below restore the real varying jitter sequence.
    cmd('r.TemporalAA.Debug.OverrideTemporalIndex 0')
    cmd('r.AntiAliasingMethod 4')
    cmd('r.ScreenPercentage ' + str(scale))
    cmd('ShowFlag.Tonemapper 1')
    cmd('gamma 2.2')
    cmd('ShowFlag.Bloom 1')
    debug(0)
    stable(False)
    ink(False)

phases = []
for scale in (100,67,50):
    phases += [
        (f'{scale}-base',1,lambda s=scale:setup(s),False),
        (f'{scale}-ink',1,lambda:ink(),False),
        (f'{scale}-mask',1,lambda:debug(120),False),
        (f'{scale}-owner',1,lambda:debug(124),False),
        (f'{scale}-stable',1,lambda:(stable(True),debug(0)),False),
        (f'{scale}-stable-mask',1,lambda:debug(120),False),
    ]
phases += [
    ('thin',1,lambda:(stable(False),ink(width=1),debug(120)),False),
    ('thick',1,lambda:ink(width=3),False),
    ('zero',1,lambda:(ink(opacity=0),debug(0)),False),
    ('tsr-static-off',8,lambda:(cmd('r.TemporalAA.Debug.OverrideTemporalIndex -1'),ink(),stable(False),debug(120)),False),
    ('tsr-static-on',8,lambda:stable(True),False),
    ('moving',12,lambda:debug(0),True),
    ('moving-mask',12,lambda:debug(120),True),
]
