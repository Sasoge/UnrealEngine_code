"""Five-band legacy/adaptive A/B, including post-motion and light-step settling.

Run on /Game/CartoonStreet/Levels/Level_Day with -reflectioncity or on /Game/NewMap
with -indirectsplitsm5 for controlled native sky. That flag only selects the
fixture: use -d3d11 -sm5 for an actual SM5 compiler/runtime regression, or
-d3d12 -sm6 for SM6. Pass the engine log and expected shader platform to the
image checker to verify the runtime target. Uses ordinary PIE frames, no asset
saves. Camera movement metrics include real motion, not just flicker.
"""
from pathlib import Path

# Reuse the established transient fixture and ordinary-frame capture machinery.
adaptive_capture_source = Path(__file__).with_name('verify_reflection_temporal_editor.py').read_text(encoding='utf-8-sig')
setup = adaptive_capture_source.split('\nphases = [', 1)[0]
setup = setup.replace('volume.set_reflection_band_count(4)', 'volume.set_reflection_band_count(5)')
setup = setup.replace('volume.set_reflection_band_range(.5 if city else .8)', 'volume.set_reflection_band_range(.624294)')
setup = setup.replace("'Automation/ReflectionTemporal'", "'Automation/ReflectionAdaptive'")
exec(compile(setup, 'adaptive_reflection_setup', 'exec'), globals())


def algorithm(value):
    cmd('r.Toon.DeferredVolumes.ReflectionAdaptiveBands ' + str(value))
    stable(True)


phases = [
    # Lumen may populate newly revealed content on the first camera sweep.
    # Prime that same path before either measured algorithm, then return/settle.
    ('prime-moving', 64, lambda: (algorithm(0), debug(84)), True),
    ('prime-return', 1, lambda: None, False),
]
for mode in ('legacy', 'adaptive', 'legacy-repeat'):
    value = 1 if mode == 'adaptive' else 0
    phases += [
        (mode + '-static', 48, lambda v=value: (algorithm(v), debug(84)), False),
        (mode + '-move-stop', 64, lambda: None, True),
        (mode + '-history', 2, lambda: debug(85), False),
        (mode + '-color', 2, lambda: debug(83), False),
    ]
    if not city and sm5:
        phases += [
            (mode + '-pulse', 48, lambda: (debug(84), sky_scale(1)), False),
            (mode + '-step', 36, lambda: sky_scale(1), False),
        ]

phases += [
    ('native-color', 1, lambda: (debug(83), [v.set_reflection_style(unreal.DeferredToonReflectionStyle.NATIVE) for v in game_volumes]), False),
    ('native-raw', 1, lambda: debug(80), False),
    ('native-history', 1, lambda: debug(85), False),
    ('algorithm-reset', 1, lambda: (algorithm(1), [v.set_reflection_style(unreal.DeferredToonReflectionStyle.HARD_BANDS) for v in game_volumes]), False),
    ('algorithm-recovered', 2, lambda: None, False),
    ('cut-accepted', 1, lambda: pc.player_camera_manager.set_game_camera_cut_this_frame(), False),
    ('recovered', 2, lambda: None, False),
    ('exposure-history', 2, lambda: cmd('r.EyeAdaptation.PreExposureOverride 4'), False),
    ('tsr-history', 2, lambda: (cmd('r.EyeAdaptation.PreExposureOverride 1'), cmd('r.AntiAliasingMethod 4'), cmd('r.ScreenPercentage 67')), False),
    ('tsr-static', 24, lambda: debug(84), False),
]

loop = '\ndef finish(' + adaptive_capture_source.split('\ndef finish(', 1)[1]
loop = loop.replace("('cut-accepted', 'settings-reset')", "('cut-accepted', 'algorithm-reset')")
loop = loop.replace('360 if phase == 0 else', "360 if phase == 0 or name == 'prime-return' else")
loop = loop.replace('pose(sample)', 'pose(min(sample, 31))')
loop = loop.replace("        pending = out /", """        if name.endswith('-pulse'):
            sky_scale(.96 if sample % 2 == 0 else 1.04)
        if name.endswith('-step'):
            # 12 low -> 12 high -> 12 low samples, without resetting history.
            sky_scale(1.6 if 12 <= sample < 24 else 1)
        pending = out /""")
exec(compile(loop, 'adaptive_reflection_capture', 'exec'), globals())
