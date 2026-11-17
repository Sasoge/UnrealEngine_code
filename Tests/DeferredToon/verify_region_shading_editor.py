"""Region shading early rejection parity and GPU timing, unsaved ordinary PIE.

Run SM5 and SM6; -regionshadetsr adds motion (use -regionshadecontrol for
phase-matched reference), -regionshadeperf repeats 1/4/8/16 style cases.
"""
from pathlib import Path
base = Path(__file__).with_name('verify_region_tiles_editor.py')
exec(compile(base.read_text(encoding='utf-8-sig'), str(base), 'exec'), globals())
out = Path(unreal.Paths.project_saved_dir()) / ('Automation/ToonRegionShading-' + platform + '-' + time.strftime('%H%M%S'))
out.mkdir(parents=True, exist_ok=True)
unreal.log('REGION_SHADING_OUTPUT: ' + str(out))
flags = unreal.SystemLibrary.get_command_line().lower()


def shading_setup(styles, mode, case='grid', tsr=False):
    tile_setup(64, 1, case if case in ('overlap', 'camera', 'scaled', 'ortho') else 'grid', tsr)
    # Letterbox at a nonzero viewport origin to cover edge/helper-lane clamping.
    cam.camera_component.set_editor_property('constrain_aspect_ratio', tsr)
    if tsr: cam.camera_component.set_editor_property('aspect_ratio', 1.5)
    while len(profiles) < 16:
        p = unreal.new_object(unreal.DeferredToonShadingProfile)
        for field in ('output_mode', 'base_color_weight', 'use_light_bands', 'light_bands',
                      'shadow_texture', 'region_texture_size', 'region_texture_origin',
                      'region_texture_rotation', 'outline_color'):
            p.set_editor_property(field, profiles[len(profiles) % 2].get_editor_property(field))
        profiles.append(p)
    for p in profiles:
        p.set_editor_property('output_mode', {
            'grade': unreal.DeferredToonVolumeOutputMode.DIRECT_LIGHT_GRADE,
            'tint': unreal.DeferredToonVolumeOutputMode.NATIVE_COMPOSITE,
            'layers': unreal.DeferredToonVolumeOutputMode.REPLACE,
        }.get(case, unreal.DeferredToonVolumeOutputMode.TOON_RECOMPOSE))
        p.set_editor_property('shadow_texture_weight', 1.)
        p.set_editor_property('shadow_texture_variation', .7)
        p.set_editor_property('enable_outline', case != 'no-outline')
        p.set_editor_property('additional_outline_sources', 0 if case == 'outline-base' else 63)
        p.set_editor_property('stabilize_outlines', tsr)
    for i, c in enumerate(sorted(game_volumes, key=lambda c:c.get_path_name())[:64]):
        c.set_shared_shading_profile(profiles[i % styles])
        # Alternating styles keep ownership boundaries in the shading test.
        if case == 'mixed' and i == 0:
            c.set_composition(unreal.DeferredToonVolumeComposition.ORDERED_OVERLAY)
        if case == 'legacy':
            c.set_composition(unreal.DeferredToonVolumeComposition.ORDERED_OVERLAY)
            c.set_enabled(i < 4)
    if case == 'unbatched': cmd('r.Toon.DeferredVolumes.BatchVolumes 0')
    if case.startswith('debug'): debug(int(case[5:]))
    cmd('r.Toon.DeferredVolumes.RegionShadeCull ' + str(0 if '-regionshadecontrol' in flags else mode))


cases = [(1,'grid'), (4,'grid'), (8,'grid'), (16,'grid')]
cases += [(4,c) for c in ('overlap','camera','scaled','ortho','mixed','unbatched','grade','tint','layers',
                         'no-outline','outline-base','legacy','debug21','debug120','debug126')]
phases=[]
for styles, case in cases:
    for mode in (0,1):
        phases.append((f'{case}-s{styles}-cull{mode}',1,lambda s=styles,m=mode,c=case:shading_setup(s,m,c),False))
if '-regionshadeperf' in flags:
    phases=[]
    for repeat in range(3):
        for styles in (1,4,8,16):
            for mode in (0,1):
                phases.append((f'perf{repeat}-s{styles}-cull{mode}',1,lambda s=styles,m=mode:shading_setup(s,m),False))
if '-regionshadetsr' in flags:
    phases=[]
    for mode in (0,1):
        phases.append((f'tsr-cull{mode}',1,lambda m=mode:shading_setup(8,m,tsr=True),False))
        phases.append((f'tsr-moving-cull{mode}',8,lambda:None,True))

# No temporal effects in the static parity matrix; avoid 160 warmup ticks per
# case. Temporal/performance runs retain the original 160 tick warmup.
if '-regionshadetsr' not in flags and '-regionshadeperf' not in flags:
    unreal.unregister_slate_post_tick_callback(handle)
    tick_src = tick_src.replace('if frame==100:', 'if frame==30:').replace('if frame<160:', 'if frame<40:')
    exec(compile(tick_src, str(base), 'exec'), globals())
    handle = unreal.register_slate_post_tick_callback(tick)
