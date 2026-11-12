"""Real jitter sequences for display-space outline stabilization.

Run before and after the change with -outlinebaseline / -outlinecandidate.
Optional -outlinecity uses the loaded city, without saving its assets.
"""
from pathlib import Path
import time

base = Path(__file__).with_name('verify_outline_temporal_editor.py')
exec(compile(base.read_text(encoding='utf-8-sig'), str(base), 'exec'), globals())
args = unreal.SystemLibrary.get_command_line().lower()
label = 'baseline' if '-outlinebaseline' in args else 'candidate'
platform = 'sm5' if '-sm5' in args else 'sm6'
out = Path(unreal.Paths.project_saved_dir()) / ('Automation/ToonOutlineStability-' +
    ('city-' if city else 'fixture-') + platform + '-' + label + '-' + time.strftime('%H%M%S'))
out.mkdir(parents=True, exist_ok=True)
unreal.log('OUTLINE_STABILITY_OUTPUT: ' + str(out))

def setup(scale):
    for volume in game_volumes:
        volume.set_outline_settings(True, unreal.LinearColor(0,0,0,1),2,1,True,True,.02)
        volume.set_additional_outline_sources(0)
    cmd('r.TemporalAA.Debug.OverrideTemporalIndex -1')
    cmd('r.AntiAliasingMethod 4')
    cmd('r.ScreenPercentage ' + str(scale))
    cmd('ShowFlag.Tonemapper 1')
    cmd('ShowFlag.Bloom 1')
    cmd('gamma 2.2')
    stable(False)
    debug(120)

phases=[]
for scale in (100,67,50):
    phases += [
        (f'{scale}-static-off',32,lambda s=scale:setup(s),False),
        (f'{scale}-static-on',32,lambda:stable(True),False),
        (f'{scale}-moving-off',24,lambda:stable(False),True),
        (f'{scale}-moving-on',24,lambda:stable(True),True),
        (f'{scale}-normal',1,lambda:debug(0),False),
    ]
