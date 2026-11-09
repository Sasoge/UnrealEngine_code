"""Reflection-only stylized screen history; transient edits, no asset saves."""
from pathlib import Path
import time
import struct
import unreal

source = Path(__file__).with_name('verify_indirect_specular_control_editor.py').read_text(encoding='utf-8-sig')
exec(compile(source.split('\nphases = [', 1)[0], 'reflection_source_setup', 'exec'), globals())
out = Path(unreal.Paths.project_saved_dir()) / 'Automation/ReflectionSourcePIE'
out.mkdir(parents=True, exist_ok=True)
level_editor = unreal.get_editor_subsystem(unreal.LevelEditorSubsystem)
level_editor.editor_set_viewport_realtime(True)
level_editor.editor_set_game_view(True)
command('viewmode lit')
command('t.IdleWhenNotForeground 0')
command('Slate.bAllowThrottling 0')
floor_material(0)
# Fix fixture transforms instead of relying on the user's saved NewMap layout.
# Place the fixture above unrelated geometry; all edits remain transient.
origin = unreal.Vector(0, 0, 10000)
for actor in actors:
    label = actor.get_actor_label()
    if label in ['Sphere', 'Cube', 'Floor', 'Plane', 'Plane2']:
        unreal.log('REFLECTION_SOURCE_ORIGINAL: ' + label + ' ' + str(actor.get_actor_location()))
        if label in ['Plane', 'Plane2']:
            actor.set_is_temporarily_hidden_in_editor(True)
            actor.set_actor_hidden_in_game(True)
            continue
        actor.set_actor_rotation(unreal.Rotator(0, 0, 0), False)
        location = origin + (unreal.Vector(0, 0, 100) if label == 'Sphere'
                             else unreal.Vector(170, 160, 100) if label == 'Cube' else unreal.Vector(0, 0, 0))
        actor.set_actor_location(location, False, False)
        actor.set_actor_scale3d(unreal.Vector(1.5, 1.5, 1.5) if label == 'Sphere'
                               else unreal.Vector(1.5, 1.5, 2) if label == 'Cube' else unreal.Vector(20, 20, 1))
        if label == 'Floor':
            component = actor.get_component_by_class(unreal.StaticMeshComponent)
            component.set_static_mesh(unreal.load_asset('/Engine/BasicShapes/Plane'))
            component.set_material(0, materials[0])
    for light in actor.get_components_by_class(unreal.SkyLightComponent):
        light.set_intensity(.3)
target = origin + unreal.Vector(20, 0, 70)
camera = origin + unreal.Vector(-600, -800, 450)
for v in volumes:
    v.set_world_location(origin, False, False)


def pose(offset=unreal.Vector(0, 0, 0)):
    position = camera + offset
    rotation = unreal.MathLibrary.find_look_at_rotation(position, target)
    if game_camera is None:
        editor.set_level_viewport_camera_info(position, rotation)
    else:
        game_camera.set_actor_location_and_rotation(position, rotation, False, True)


game_camera = None
pose()
apply('set_stylized_reflection_source', False)
apply('set_material_occlusion_mode', unreal.DeferredToonMaterialOcclusionMode.DISABLED)
apply('set_direct_specular_style', unreal.DeferredToonDirectSpecularStyle.NATIVE)
apply('set_direct_specular_intensity', 0)
apply('set_only_tagged_reflections', True)
apply('set_override_emissive', True)
apply('set_emissive_intensity', 0)
apply('set_lit_color_replace_weight', 1)
apply('set_shadow_color_replace_weight', 1)
apply('set_base_color_weight', 0)
override(True)
intensity(1)
other(0)
diffuse(0)
for v in volumes:
    bands = list(v.get_editor_property('light_bands'))
    for band in bands:
        band.set_editor_property('color', unreal.LinearColor(.03, .03, .3, 1))
    v.set_light_bands(bands)
    unreal.log('REFLECTION_SOURCE_SETTINGS: ' + str(v.get_editor_property('light_bands')))
for component in floors:
    component.set_editor_property('component_tags', [unreal.Name('ToonReflection')])
command('r.Toon.DeferredVolumes.ReflectionSource 1')
command('r.ProfileGPU.ShowUI 0')


def enabled(value):
    apply('set_stylized_reflection_source', value)


def palette(rgb):
    for v in volumes:
        bands = list(v.get_editor_property('light_bands'))
        for band in bands:
            band.set_editor_property('color', unreal.LinearColor(*rgb, 1))
        v.set_light_bands(bands)


phases = [
    ('receivers', [lambda: d(82)]),
    ('native', [lambda: d(0)]),
    ('styled', [lambda: enabled(True)]),
    ('styled-steady', []),
    ('profile-styled', [lambda: command('profilegpu')]),
    ('disabled', [lambda: enabled(False)]),
    ('profile-native', [lambda: command('profilegpu')]),
    ('restored', [lambda: enabled(True)]),
    ('master-off', [lambda: command('r.Toon.DeferredVolumes.ReflectionSource 0')]),
    ('master-restored', [lambda: command('r.Toon.DeferredVolumes.ReflectionSource 1')]),
    ('palette-changed', [lambda: palette((.3, .03, .03))]),
    ('palette-restored', [lambda: palette((.03, .03, .3))]),
    ('preexposure', [lambda: command('r.EyeAdaptation.PreExposureOverride 4')]),
    ('preexposure-restored', [lambda: command('r.EyeAdaptation.PreExposureOverride 1')]),
    ('percentage-70', [lambda: command('r.ScreenPercentage 70')]),
    ('percentage-100', [lambda: command('r.ScreenPercentage 100')]),
    ('tsr-67', [lambda: command('r.AntiAliasingMethod 4'), lambda: command('r.ScreenPercentage 67')]),
    ('moved', [lambda: pose(unreal.Vector(250, 0, 0))]),
    ('returned', [pose, lambda: command('r.AntiAliasingMethod 0'), lambda: command('r.ScreenPercentage 100')]),
    ('camera-cut', [lambda: pc.player_camera_manager.set_game_camera_cut_this_frame()]),
    ('cut-recovered', []),
    ('other-full', [lambda: other(1)]),
    ('other-full-steady', []),
    ('other-restored', [lambda: other(0)]),
    ('offscreen-native', [lambda: enabled(False), lambda: command('r.Lumen.Reflections.ScreenTraces 0'),
                          lambda: command('r.Lumen.Reflections.SampleSceneColorAtHit 0'),
                          lambda: command('r.Lumen.Reflections.DistantScreenTraces 0')]),
    ('offscreen-styled', [lambda: enabled(True)]),
    ('gi-zero', [lambda: enabled(False), lambda: intensity(0), lambda: diffuse(0), lambda: floor_material(1),
                 lambda: command('r.Lumen.Reflections.ScreenTraces 1'),
                 lambda: command('r.Lumen.Reflections.SampleSceneColorAtHit 1')]),
    ('gi-native', [lambda: diffuse(1)]),
    ('gi-styled', [lambda: enabled(True)]),
    ('gi-styled-steady', []),
    ('gi-restored', [lambda: enabled(False)]),
]
# Ordinary PIE frames preserve histories; HighResShot rebuilds the view and is
# unsuitable for testing this feature. Reuse the existing dev-only viewport helper.
capture_camera = unreal.get_editor_subsystem(unreal.EditorActorSubsystem).spawn_actor_from_class(
    unreal.CameraActor, camera, unreal.MathLibrary.find_look_at_rotation(camera, target))
capture_camera.set_actor_label('DeferredToonReflectionSourceTestCamera')
capture_camera.camera_component.set_editor_property('constrain_aspect_ratio', False)
level_editor.editor_set_viewport_realtime(False)
level_editor.editor_request_begin_play()
unreal.EditorPythonScripting.set_keep_python_script_alive(True)
game_world = pc = pending = None
frame = phase = 0
busy = finished = False
started = time.monotonic()


def command(text):
    unreal.SystemLibrary.execute_console_command(world, text, pc)


def finish(ok, reason):
    global finished
    finished = True
    unreal.log(('REFLECTION_SOURCE_GPU_PASS: ' if ok else 'REFLECTION_SOURCE_GPU_FAILED: ') + reason)
    if pc:
        command('Toon.Test.ViewportSize 0 0')
    level_editor.editor_request_end_play()
    level_editor.editor_set_viewport_realtime(True)
    unreal.unregister_slate_post_tick_callback(handle)
    unreal.EditorPythonScripting.set_keep_python_script_alive(False)


def tick(delta):
    global world, game_world, pc, game_camera, volumes, floors, frame, phase, pending, busy
    if busy or finished:
        return
    busy = True
    try:
        if time.monotonic() - started > 600:
            raise RuntimeError('PIE capture timeout')
        if game_world is None:
            worlds = unreal.EditorLevelLibrary.get_pie_worlds(False)
            if not worlds:
                return
            world = worlds[0]
            pc = unreal.GameplayStatics.get_player_controller(world, 0)
            if pc is None:
                return
            game_world = world
            game_actors = unreal.GameplayStatics.get_all_actors_of_class(world, unreal.Actor)
            volumes = [c for a in game_actors for c in a.get_components_by_class(unreal.DeferredToonVolumeComponent)]
            floors = [c for a in game_actors if a.get_actor_label() == 'Floor'
                      for c in a.get_components_by_class(unreal.StaticMeshComponent)]
            assert volumes
            game_camera = next(a for a in game_actors if a.get_actor_label() == 'DeferredToonReflectionSourceTestCamera')
            pc.set_view_target_with_blend(game_camera, 0)
            pose()
            for text in ['Toon.Test.ViewportSize 960 540', 'gamma 1', 'ShowFlag.Tonemapper 0',
                         'ShowFlag.Bloom 0', 'ShowFlag.MotionBlur 0', 'r.AntiAliasingMethod 0',
                         'r.ScreenPercentage 100', 'r.EyeAdaptation.PreExposureOverride 1',
                         'r.Lumen.ScreenTracingSource 0', 'r.Toon.DeferredVolumes.ReflectionSource 1']:
                command(text)
        if pending is not None:
            if not pending.exists():
                return
            dimensions = struct.unpack('>II', pending.read_bytes()[16:24])
            if dimensions != (960, 540):
                pending.unlink()
                pending = None
                frame = 159
                return
            pending = None
            phase += 1
            frame = 0
        if phase == len(phases):
            finish(True, 'ordinary game frames captured; no map or asset saved')
            return
        name, actions = phases[phase]
        if frame == 0:
            for action in actions:
                action()
            unreal.log('REFLECTION_SOURCE_PHASE: ' + name)
        frame += 1
        if frame >= (600 if phase == 0 else 1 if name == 'camera-cut' else 160):
            pending = out / (name + '.png')
            if pending.exists():
                pending.unlink()
            command('Shot filename="' + str(pending) + '" -nosuffix')
    except Exception as exc:
        finish(False, str(exc))
    finally:
        busy = False


handle = unreal.register_slate_post_tick_callback(tick)
