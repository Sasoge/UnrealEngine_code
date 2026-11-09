"""City smoke capture of existing authored shading; transient changes, no saves."""
from pathlib import Path
import time
import struct
import unreal

editor = unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem)
level_editor = unreal.get_editor_subsystem(unreal.LevelEditorSubsystem)
world = editor.get_editor_world()
actors = unreal.get_editor_subsystem(unreal.EditorActorSubsystem).get_all_level_actors()
volumes = [c for a in actors for c in a.get_components_by_class(unreal.DeferredToonVolumeComponent)]
assert volumes
volumes.sort(key=lambda v: v.get_path_name())
camera, rotation = editor.get_level_viewport_camera_info()
camera += unreal.Vector(0, 0, 200)
rotation.pitch = -15
target = camera + unreal.MathLibrary.get_forward_vector(rotation) * 1200
unreal.log('REFLECTION_SOURCE_CITY_CAMERA: ' + str(camera) + ' ' + str(rotation))
game_camera = None
out = Path(unreal.Paths.project_saved_dir()) / 'Automation/ReflectionSourceCity'
out.mkdir(parents=True, exist_ok=True)
for v in volumes:
    unreal.log('REFLECTION_SOURCE_CITY_VOLUME: ' + v.get_path_name() + ' mode=' + str(v.get_editor_property('output_mode'))
               + ' blend=' + str(v.get_editor_property('blend_weight'))
               + ' shadow_curve=' + str(v.get_editor_property('shadow_color_curve')))
    v.set_debug_view(unreal.DeferredToonDebugView.CONSOLE_GLOBAL)
    v.set_stylized_reflection_source(False)
    v.set_override_indirect_specular(True)
    v.set_indirect_specular_intensity(1)
    # Exercise the source independent of any unfinished receiver tag setup.
    v.set_only_tagged_reflections(False)
    v.set_enabled(v == volumes[0])
# Use the existing first box's authored palette/lighting settings, with deterministic
# coverage and mode for this source test. The user's saved boxes remain untouched.
v = volumes[0]
v.set_output_mode(unreal.DeferredToonVolumeOutputMode.DIRECT_LIGHT_GRADE)
v.set_blend_weight(1)
v.set_box_extent(unreal.Vector(100000, 100000, 100000))
v.set_world_scale3d(unreal.Vector(1, 1, 1))
v.set_world_location(unreal.Vector(0, 0, 0), False, False)
v.set_edge_falloff(0)


def enabled(value):
    for v in volumes:
        v.set_stylized_reflection_source(value)


def pose(offset=unreal.Vector(0, 0, 0)):
    position = camera + offset
    game_camera.set_actor_location_and_rotation(position, unreal.MathLibrary.find_look_at_rotation(position, target), False, True)


phases = [
    ('native', [lambda: command('r.Toon.DeferredVolumes.DebugView 0')]),
    ('styled', [lambda: enabled(True)]),
    ('styled-steady', []),
    ('moved', [lambda: pose(unreal.Vector(100, 0, 0))]),
    ('restored', [pose, lambda: enabled(False)]),
]
shared = Path(__file__).with_name('verify_reflection_source_editor.py').read_text(encoding='utf-8')
loop = shared.split('# Ordinary PIE frames', 1)[1]
loop = '# Ordinary PIE frames' + loop
# Preserve the city's display/AA settings instead of the diagnostic fixture's linear display.
loop = loop.replace("'gamma 1', 'ShowFlag.Tonemapper 0',", "'gamma 2.2', 'ShowFlag.Tonemapper 1',")
loop = loop.replace("'r.AntiAliasingMethod 0',", "'r.AntiAliasingMethod 4',")
loop = loop.replace("'Toon.Test.ViewportSize 960 540',", "'Toon.Test.ViewportSize 960 540', 'r.Toon.LightingShadowBuffers 1', 'r.Toon.DeferredVolumes 1',")
exec(compile(loop, 'reflection_source_city_loop', 'exec'), globals())
