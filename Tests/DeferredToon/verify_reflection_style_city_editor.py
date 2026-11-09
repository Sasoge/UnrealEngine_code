"""City visual smoke check; existing palette, transient overrides, no asset saves."""
from pathlib import Path
import time
import unreal

editor = unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem)
world = editor.get_editor_world()
actors = unreal.get_editor_subsystem(unreal.EditorActorSubsystem).get_all_level_actors()
volumes = sorted([c for a in actors for c in a.get_components_by_class(unreal.DeferredToonVolumeComponent)], key=lambda v: v.get_path_name())
assert volumes
camera, rotation = editor.get_level_viewport_camera_info()
camera += unreal.Vector(0, 0, 200)
rotation.pitch = -15
editor.set_level_viewport_camera_info(camera, rotation)
out = Path(unreal.Paths.project_saved_dir()) / 'Automation/ReflectionStyleCity'
out.mkdir(parents=True, exist_ok=True)
unreal.log('REFLECTION_STYLE_CITY_CAMERA: ' + str(camera) + ' ' + str(rotation))


def command(text):
    unreal.SystemLibrary.execute_console_command(world, text)


for text in ['r.Toon.DeferredVolumes 1', 'r.Toon.LightingShadowBuffers 1', 'r.Toon.DeferredVolumes.DebugView 0',
             'r.Lumen.ScreenTracingSource 0', 'r.EyeAdaptationQuality 0', 'r.EyeAdaptation.PreExposureOverride 1',
             'r.ScreenPercentage 100', 'ShowFlag.SelectionOutline 0', 'r.ProfileGPU.ShowUI 0']:
    command(text)
for volume in volumes:
    volume.set_debug_view(unreal.DeferredToonDebugView.CONSOLE_GLOBAL)
    volume.set_enabled(volume == volumes[0])
v = volumes[0]
v.set_output_mode(unreal.DeferredToonVolumeOutputMode.DIRECT_LIGHT_GRADE)
v.set_blend_weight(1)
v.set_box_extent(unreal.Vector(100000, 100000, 100000))
v.set_world_scale3d(unreal.Vector(1, 1, 1))
v.set_world_location(unreal.Vector(0, 0, 0), False, False)
v.set_edge_falloff(0)
v.set_override_indirect_specular(True)
v.set_indirect_specular_intensity(1)
# Fixture/decals tests check gating separately; this view checks reflection image shape.
v.set_only_tagged_reflections(False)
v.set_reflection_style(unreal.DeferredToonReflectionStyle.NATIVE)
v.set_reflection_detail_radius(2)
v.set_reflection_band_count(4)
v.set_reflection_band_range(.5)
phases = [
    ('native', []),
    ('styled', [lambda: v.set_reflection_style(unreal.DeferredToonReflectionStyle.HARD_BANDS)]),
    ('raw', [lambda: command('r.Toon.DeferredVolumes.DebugView 80')]),
    ('styled-reflection', [lambda: command('r.Toon.DeferredVolumes.DebugView 83')]),
    ('bands', [lambda: command('r.Toon.DeferredVolumes.DebugView 84')]),
    ('restored', [lambda: command('r.Toon.DeferredVolumes.DebugView 0'), lambda: v.set_reflection_style(unreal.DeferredToonReflectionStyle.NATIVE)]),
]
source = Path(__file__).with_name('verify_indirect_diffuse_editor.py').read_text(encoding='utf-8-sig')
loop = source.split('\nphase = 0\n', 1)[1]
loop = loop.replace('INDIRECT_DIFFUSE_GPU_', 'REFLECTION_STYLE_CITY_GPU_').replace('INDIRECT_DIFFUSE_PHASE:', 'REFLECTION_STYLE_CITY_PHASE:')
exec(compile('\nphase = 0\n' + loop, 'reflection_style_city_loop', 'exec'), globals())
