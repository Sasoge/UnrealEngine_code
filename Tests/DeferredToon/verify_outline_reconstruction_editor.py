"""Independent coverage TAA: exposure isolation and movement-to-stop recovery.

Ordinary offscreen PIE frames; no asset saves. See check_outline_reconstruction.py.
"""
from pathlib import Path
import time

base = Path(__file__).with_name('verify_outline_temporal_editor.py')
exec(compile(base.read_text(encoding='utf-8-sig'), str(base), 'exec'), globals())
out = Path(unreal.Paths.project_saved_dir()) / ('Automation/ToonOutlineReconstruction-' + platform + '-' + time.strftime('%H%M%S'))
out.mkdir(parents=True, exist_ok=True)
unreal.log('OUTLINE_RECONSTRUCTION_OUTPUT: ' + str(out))

def setup():
    for volume in game_volumes:
        volume.set_outline_settings(True, unreal.LinearColor(0,0,0,1),2,1,True,True,.02)
        volume.set_additional_outline_sources(0)
    for c in ['r.TemporalAA.Debug.OverrideTemporalIndex 0', 'r.AntiAliasingMethod 4',
              'r.ScreenPercentage 67', 'ShowFlag.Tonemapper 1', 'gamma 2.2']:
        cmd(c)
    stable(True)
    debug(120)

phases = [
    ('mask-one', 1, setup, False),
    ('mask-quarter', 1, lambda:cmd('r.EyeAdaptation.PreExposureOverride 0.25'), False),
    ('mask-four', 1, lambda:cmd('r.EyeAdaptation.PreExposureOverride 4'), False),
    ('mask-restored', 1, lambda:cmd('r.EyeAdaptation.PreExposureOverride 1'), False),
    ('moving', 24, lambda:cmd('r.TemporalAA.Debug.OverrideTemporalIndex -1'), True),
    # Scheduler's "cut" label bypasses warm-up, but we intentionally DON'T mark
    # a camera cut. This checks disocclusion/settling after the camera returns.
    ('cut', 24, lambda:None, False),
    ('settled', 24, lambda:None, False),
]
