"""Temporal ink integration: width 1/2/3, internal lines, black cores, exposure,
and local static/moving coverage. Ordinary PIE frames; no user assets saved.
Use -outlinetaa to test native TAA at 100% and TAAU at lower resolutions.
"""
from pathlib import Path
import time

base = Path(__file__).with_name('verify_outline_temporal_editor.py')
exec(compile(base.read_text(encoding='utf-8-sig'), str(base), 'exec'), globals())
taa = '-outlinetaa' in unreal.SystemLibrary.get_command_line().lower()
aa = 'taa' if taa else 'tsr'
out = Path(unreal.Paths.project_saved_dir()) / ('Automation/ToonOutline' + aa.upper() + 'Ink-' + time.strftime('%H%M%S'))
out.mkdir(parents=True, exist_ok=True)
unreal.log('OUTLINE_' + aa.upper() + '_INK_OUTPUT: ' + str(out))

def ink(enabled=True, w=2, silhouette=True, opacity=1):
    for volume in game_volumes:
        volume.set_outline_settings(enabled, unreal.LinearColor(0,0,0,1),w,opacity,silhouette,True,.02)
        volume.set_additional_outline_sources(63 if city else 0)
        volume.set_stabilize_outlines(True)

def setup(scale):
    if taa:
        cmd('r.Toon.Outline.TAAInk 1')
        cmd('r.TemporalAA.Upsampling ' + ('0' if scale == 100 else '1'))
    for c in ['r.AntiAliasingMethod ' + ('2' if taa else '4'), 'r.ScreenPercentage '+str(scale),
              'r.TemporalAA.Debug.OverrideTemporalIndex 0', 'ShowFlag.Tonemapper 1',
              'ShowFlag.Bloom 1', 'gamma 2.2', 'r.EyeAdaptation.PreExposureOverride 1']: cmd(c)
    ink(False); debug(0)

# Startup gets a longer warm-up. Paired comparisons then all use an identical
# 40-frame post-cut history age, rather than comparing 240 frames to 40.
phases=[('warmup',1,lambda:setup(100),False)]
for scale in (100,67,50):
    phases.append((f'{scale}-base',1,lambda s=scale:setup(s),False))
    for w in (1,2,3):
        phases += [
            (f'{scale}-w{w}-ink',1,lambda w=w:(ink(w=w),debug(0)),False),
            (f'{scale}-w{w}-mask',1,lambda:debug(120),False),
            (f'{scale}-w{w}-internal',1,lambda w=w:ink(w=w,silhouette=False),False),
        ]
    phases.append((f'{scale}-zero',1,lambda:(ink(opacity=0),debug(0)),False))
    phases.append((f'{scale}-zero-mask',1,lambda:debug(120),False))
phases += [
    ('exposure-one',1,lambda:(ink(w=2),debug(120)),False),
    ('exposure-quarter',1,lambda:cmd('r.EyeAdaptation.PreExposureOverride .25'),False),
    ('exposure-four',1,lambda:cmd('r.EyeAdaptation.PreExposureOverride 4'),False),
    ('exposure-restored',1,lambda:cmd('r.EyeAdaptation.PreExposureOverride 1'),False),
]
for w in (1,2):
    prefix=f'{aa}-w{w}'
    phases += [
        (prefix+'-static',24,lambda w=w:(setup(67),ink(w=w),debug(120),cmd('r.TemporalAA.Debug.OverrideTemporalIndex -1')),False),
        (prefix+'-moving',24,lambda:None,True),
        (prefix+'-stop',24,lambda:None,False),
        (prefix+'-normal',1,lambda:debug(0),False),
    ]

if taa and not city:
    # Pure translation uncovers a stationary sky. A simultaneous pan gives
    # the sky a velocity and hides failures of the ink rejection rule.
    original_pose = pose
    def pose(i):
        name = phases[phase][0]
        if name.startswith('taa-slide-'):
            y = (23-i)*7 if name.endswith('-move') else 0
            cam.set_actor_location_and_rotation(unreal.Vector(-650, -850+y, 160),
                unreal.Rotator(pitch=0, yaw=rotation.yaw, roll=0), False, True)
        else:
            original_pose(i)

    phases += [
        ('taa-slide-move',24,lambda:(setup(67),ink(w=2),debug(120),cmd('r.TemporalAA.Debug.OverrideTemporalIndex -1')),True),
        ('taa-slide-stop',24,lambda:None,False),
        # A stopped history may itself still contain ghosts after 24 frames.
        ('taa-slide-reference',4,lambda:pc.player_camera_manager.set_game_camera_cut_this_frame(),False),
    ]

if '-outlinetemporalonly' in unreal.SystemLibrary.get_command_line().lower():
    phases=[p for p in phases if p[0].startswith(aa+'-')]

# The shared scheduler already restores pose at each phase and captures ordinary
# frames. Remove its 40-frame warm-up on stop to catch immediate recovery/trails.
original_tick=tick
unreal.unregister_slate_post_tick_callback(handle)
source=base.read_text(encoding='utf-8-sig')
tick_source=source[source.index('def tick(dt):'):source.index('handle=unreal.register_slate_post_tick_callback(tick)')]
tick_source=tick_source.replace("name in ('cut','settings-reset')", "name.endswith('-stop') or name in ('cut','settings-reset')")
tick_source=tick_source.replace('>600:', '>1200:')
tick_source=tick_source.replace("if frame==0:pose(0);action();unreal.log('OUTLINE_TEMPORAL_PHASE: '+name)",
    "if frame==0:\n            pose(0);action();unreal.log('OUTLINE_TEMPORAL_PHASE: '+name)\n            if not name.startswith(aa+'-'): pc.player_camera_manager.set_game_camera_cut_this_frame()")
exec(compile(tick_source,str(base),'exec'),globals())
handle=unreal.register_slate_post_tick_callback(tick)
