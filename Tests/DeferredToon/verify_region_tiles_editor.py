"""Compare full region scan with tiled candidates and record ProfileGPU events.

Uses an unsaved PIE fixture on SM5/SM6. -regiontiletsr adds TSR and motion;
-regiontileperf repeats the 8/64/128 region timing cases. No user assets saved.
"""
from pathlib import Path
import math
base = Path(__file__).with_name('verify_regions_editor.py')
exec(compile(base.read_text(encoding='utf-8-sig'), str(base), 'exec'), globals())
out = Path(unreal.Paths.project_saved_dir()) / ('Automation/ToonRegionTiles-' + platform + '-' + time.strftime('%H%M%S'))
out.mkdir(parents=True, exist_ok=True)
unreal.log('REGION_TILES_OUTPUT: ' + str(out))
for i in range(119):
    a = actor_system.spawn_actor_from_class(unreal.DeferredToonVolume, unreal.Vector(0, 0, 0))
    a.set_actor_label('RegionTileTest' + str(i))


def tile_setup(count, mode, arrangement='grid', tsr=False):
    setup(count, texture=True)
    cam.camera_component.set_projection_mode(unreal.CameraProjectionMode.ORTHOGRAPHIC if arrangement == 'ortho' else unreal.CameraProjectionMode.PERSPECTIVE)
    if arrangement == 'ortho': cam.camera_component.set_ortho_width(1800.)
    cmd('r.Toon.DeferredVolumes.MaxVisible 256')
    # Optional temporal control: repeat the same full-scan path at the second
    # sequence position to measure ordinary TSR jitter/history differences.
    if '-regiontileselftest' in unreal.SystemLibrary.get_command_line().lower(): mode = 0
    cmd('r.Toon.DeferredVolumes.RegionTiles ' + str(mode))
    cols = math.ceil(math.sqrt(count))
    rows = math.ceil(count / cols)
    for i, c in enumerate(sorted(game_volumes, key=lambda c:c.get_path_name())[:count]):
        c.set_shared_shading_profile(profiles[i % 2])
        c.set_blend_weight(.5 + .05*(i % 4))
        if arrangement != 'overlap':
            c.set_world_location(unreal.Vector(-500+(i % cols+.5)*1000/cols, -500+(i//cols+.5)*1000/rows, 150), False, False)
            c.set_box_extent(unreal.Vector(500/cols+10, 500/rows+10, 400))
            c.set_world_rotation(unreal.Rotator(0, 13*(i % 3), 0), False, False)
            c.set_edge_falloff(.2 if i % 3 == 0 else 0.)
        if arrangement == 'camera' and i == 0:
            c.set_world_location(position, False, False)
            c.set_box_extent(unreal.Vector(500, 500, 500))
        if arrangement == 'scaled':
            c.set_world_scale3d(unreal.Vector(-1.5, .75, 1.1))
    if tsr:
        cmd('r.AntiAliasingMethod 4')
        cmd('r.ScreenPercentage 67')
        cmd('ShowFlag.Tonemapper 1')
        for p in profiles: p.set_editor_property('stabilize_outlines', True)


phases = []
for n in (1, 4, 8, 16, 64, 128):
    for mode in (0, 2):
        phases.append((f'grid-n{n}-tiles{mode}',1,lambda n=n,m=mode:tile_setup(n,m),False))
for arrangement in ('overlap', 'camera', 'scaled', 'ortho'):
    for mode in (0, 2):
        phases.append((f'{arrangement}-n64-tiles{mode}',1,lambda m=mode,a=arrangement:tile_setup(64,m,a),False))
if '-regiontiletsr' in unreal.SystemLibrary.get_command_line().lower():
    phases=[]
    for mode in (0,2):
        phases.append((f'tsr-tiles{mode}',1,lambda m=mode:tile_setup(64,m,tsr=True),False))
        phases.append((f'tsr-moving-tiles{mode}',8,lambda:None,True))
if '-regiontileperf' in unreal.SystemLibrary.get_command_line().lower():
    phases=[]
    for repeat in range(3):
        for n in (8,64,128):
            for mode in (0,2):
                phases.append((f'perf{repeat}-n{n}-tiles{mode}',1,lambda n=n,m=mode:tile_setup(n,m),False))
