"""Profile the saved city's real styles, without saving any assets.

Ordinary offscreen PIE draws, 1920x1080 output / TSR 67%. Three repeats of
individual layer bypasses. Native lighting exports remain enabled even in
the volumes-off case, so this is not an unmodified-engine comparison.
Use -filterperf for paired AORegionCull / ReflectionReceiverTiles measurements.
Use -aocoverageperf for paired full-view / AO work-rectangle measurements.
Use -regiondetailperf to compare all-near, mixed and all-far city regions.
Add -compactregion to exercise a small near box whose projection can be cropped.
"""
from pathlib import Path
import json
import time
import unreal

editor = unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem)
level = unreal.get_editor_subsystem(unreal.LevelEditorSubsystem)
actor_system = unreal.get_editor_subsystem(unreal.EditorActorSubsystem)
position, rotation = editor.get_level_viewport_camera_info()
camera = actor_system.spawn_actor_from_class(unreal.CameraActor, position, rotation)
camera.set_actor_label('ToonCityProfileCamera')
camera.camera_component.set_editor_property('constrain_aspect_ratio', False)
out = Path(unreal.Paths.convert_relative_path_to_full(unreal.Paths.project_saved_dir())) / ('Automation/ToonCityLayers-' + time.strftime('%H%M%S'))
out.mkdir(parents=True, exist_ok=True)
unreal.log('CITY_LAYERS_OUTPUT: ' + str(out))
unreal.log('CITY_LAYERS_CAMERA: ' + str(position) + ' ' + str(rotation))
level.editor_set_viewport_realtime(False)
level.editor_request_begin_play()
unreal.EditorPythonScripting.set_keep_python_script_alive(True)
world = pc = None
volumes, profiles, settings = [], [], []
phase = frame = 0
busy = finished = False
started = time.monotonic()
cases = ['baseline', 'no-ao', 'native-reflection', 'no-outline', 'volumes-off']
filter_perf = '-filterperf' in unreal.SystemLibrary.get_command_line().lower()
if filter_perf:
    cases = ['reference', 'ao-region', 'reflection-tiles', 'optimized']
coverage_perf = '-aocoverageperf' in unreal.SystemLibrary.get_command_line().lower()
if coverage_perf:
    cases = ['reference', 'ao-region']
detail_perf = '-regiondetailperf' in unreal.SystemLibrary.get_command_line().lower()
if detail_perf:
    cases = ['all-near', 'mixed', 'all-far']
    compact_region = '-compactregion' in unreal.SystemLibrary.get_command_line().lower()
phases = [(r, name) for r in range(3) for name in (cases if r % 2 == 0 else cases[::-1])]

if detail_perf:
    # The near box begins 460 cm ahead. Move the camera out and back through
    # both thresholds without a cut, measuring the same style in both boxes.
    phases += [(0, name) for name in ('view-near', 'hold-near', 'cross-far', 'hold-far', 'return-near')]

def cmd(value): unreal.SystemLibrary.execute_console_command(world, value, pc)

def configure(name):
    cmd('r.Toon.DeferredVolumes ' + ('0' if name == 'volumes-off' else '1'))
    if detail_perf:
        shifts = {'view-near': 0, 'hold-near': -180, 'cross-far': -280, 'hold-far': -140, 'return-near': 0}
        cam.set_actor_location(position + heading * shifts.get(name, 0), False, True)
        cmd('r.Toon.DeferredVolumes.RegionDetailDistance ' + str({'all-near': 0, 'all-far': 50}.get(name, 600)))
        cmd('r.Toon.DeferredVolumes.RegionDetailHysteresis 100')
        cmd('r.Toon.DeferredVolumes.RegionDetailDebug ' + str(int(name in shifts)))
        if name not in shifts or name == 'view-near':
            pc.player_camera_manager.set_game_camera_cut_this_frame()
        return
    if coverage_perf:
        cmd('r.Toon.DeferredVolumes.AORegionCull ' + str(int(name == 'ao-region')))
    if filter_perf:
        cmd('r.Toon.DeferredVolumes.AORegionCull ' + str(int(name in ('ao-region', 'optimized'))))
        cmd('r.Toon.DeferredVolumes.ReflectionReceiverTiles ' + str(int(name in ('reflection-tiles', 'optimized'))))
    for p, s in zip(profiles, settings):
        for key, value in s.items(): p.set_editor_property(key, value)
        if name == 'no-ao': p.set_editor_property('indirect_occlusion_mode', unreal.DeferredToonIndirectOcclusionMode.NATIVE)
        if name == 'native-reflection': p.set_editor_property('reflection_style', unreal.DeferredToonReflectionStyle.NATIVE)
        if name == 'no-outline': p.set_editor_property('enable_outline', False)
        p.notify_shading_changed()
    pc.player_camera_manager.set_game_camera_cut_this_frame()

def finish(ok, message):
    global finished
    finished = True
    unreal.log(('CITY_LAYERS_PASS: ' if ok else 'CITY_LAYERS_FAILED: ') + message)
    if pc is not None: cmd('Toon.Test.ViewportSize 0 0')
    level.editor_request_end_play()
    level.editor_set_viewport_realtime(True)
    unreal.unregister_slate_post_tick_callback(handle)
    unreal.EditorPythonScripting.set_keep_python_script_alive(False)

def tick(dt):
    global world, pc, phase, frame, busy, volumes, cam, heading
    if busy or finished: return
    busy = True
    try:
        if time.monotonic() - started > 900: raise RuntimeError('timeout')
        if world is None:
            worlds = unreal.EditorLevelLibrary.get_pie_worlds(False)
            if not worlds: return
            world = worlds[0]
            pc = unreal.GameplayStatics.get_player_controller(world, 0)
            if pc is None: world = None; return
            cam = next(a for a in unreal.GameplayStatics.get_all_actors_of_class(world, unreal.CameraActor) if a.get_actor_label() == 'ToonCityProfileCamera')
            pc.set_view_target_with_blend(cam, 0)
            volumes = sorted([c for a in unreal.GameplayStatics.get_all_actors_of_class(world, unreal.Actor)
                              for c in a.get_components_by_class(unreal.DeferredToonVolumeComponent)], key=lambda c:c.get_path_name())
            assert volumes, 'No volumes in saved map'
            manifest = []
            clones = {}
            for c in volumes:
                original = c.get_editor_property('shared_shading_profile')
                key = original.get_path_name() if original else c.get_path_name()
                p = clones.get(key)
                if p is None:
                    p = unreal.new_object(unreal.DeferredToonShadingProfile)
                    p.copy_from_volume(c)
                    clones[key] = p
                    profiles.append(p)
                    settings.append({key:p.get_editor_property(key) for key in ('indirect_occlusion_mode', 'reflection_style', 'enable_outline')})
                manifest.append(dict(component=c.get_path_name(), location=str(c.get_world_location()),
                    shared_profile=original.get_path_name() if original else None, scale=str(c.get_world_scale()),
                    extent=str(c.get_editor_property('box_extent')), composition=str(c.get_editor_property('composition')),
                    **{key:str(p.get_editor_property(key)) for key in ('output_mode','indirect_occlusion_mode','indirect_occlusion_strength',
                    'override_indirect_specular','indirect_specular_intensity','reflection_style','reflection_detail_radius','only_tagged_reflections',
                    'enable_outline','additional_outline_sources','stabilize_outlines')}))
                c.set_shared_shading_profile(p)
                c.set_debug_view(unreal.DeferredToonDebugView.CONSOLE_GLOBAL)
            if detail_perf:
                assert len(volumes) >= 2
                yaw = unreal.Rotator(yaw=rotation.yaw)
                heading = unreal.MathLibrary.get_forward_vector(yaw)
                for index, c in enumerate(volumes):
                    c.set_enabled(index < 2)
                    if index >= 2: continue
                    c.set_shared_shading_profile(profiles[0])
                    c.set_composition(unreal.DeferredToonVolumeComposition.REGION)
                    c.set_world_location(position + heading * (700 if index == 0 else 2500), False, True)
                    c.set_world_rotation(yaw, False, True)
                    c.set_world_scale3d(unreal.Vector(1, 1, 1))
                    near_extent = unreal.Vector(240, 150, 210) if compact_region else unreal.Vector(240, 340, 1200)
                    c.set_box_extent(near_extent if index == 0 else unreal.Vector(1550, 2500, 1400))
                    c.set_edge_falloff(0.)
                    c.set_blend_weight(1.)
                profiles[0].set_editor_property('indirect_occlusion_mode', unreal.DeferredToonIndirectOcclusionMode.HARD_TWO_TONE)
                profiles[0].set_editor_property('indirect_occlusion_strength', 1.)
                profiles[0].notify_shading_changed()
            (out/'settings.json').write_text(json.dumps(manifest, indent=2), encoding='utf-8')
            unreal.log('CITY_LAYERS_SETTINGS: ' + json.dumps(manifest))
            for value in ['Toon.Test.ViewportSize 1920 1080','r.AntiAliasingMethod 4','r.ScreenPercentage 67',
                          'r.Toon.DeferredVolumes.DebugView 0','r.ProfileGPU.ShowUI 0','r.RDG.Events 3','r.EmitDrawEvents 1',
                          't.IdleWhenNotForeground 0','r.VSync 0','t.MaxFPS 0','ShowFlag.SelectionOutline 0']:
                cmd(value)
        if phase >= len(phases): finish(True, 'all phases sampled; no assets saved'); return
        repeat, name = phases[phase]
        if frame == 0:
            configure(name)
            unreal.log(f'CITY_LAYERS_PHASE: r{repeat}-{name}')
        if frame in (110, 150): cmd('ProfileGPU')
        if frame == 160 and repeat == 0: cmd('Shot filename="' + str(out/(name+'.png')) + '" -nosuffix')
        cmd('Toon.Test.DrawFrame')
        frame += 1
        if frame >= 180: frame = 0; phase += 1
    except Exception as e: finish(False, str(e))
    finally: busy = False

handle = unreal.register_slate_post_tick_callback(tick)
