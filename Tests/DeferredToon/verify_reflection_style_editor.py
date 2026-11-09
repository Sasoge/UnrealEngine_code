"""Completed-reflection styling GPU checks; /Game/NewMap, no asset saves.

Use -indirectsplitsm5 for stable non-Lumen sky input (also works on SM6).
Without that flag, exercise native Lumen reflections. No Computer Use capture.
"""
from pathlib import Path
import unreal

source = Path(__file__).with_name('verify_indirect_specular_control_editor.py').read_text(encoding='utf-8-sig')
exec(compile(source.split('\nphases = [', 1)[0], 'reflection_style_setup', 'exec'), globals())
out = Path(unreal.Paths.project_saved_dir()) / ('Automation/ReflectionStyleSky' if sm5 else 'Automation/ReflectionStyleLumen')
out.mkdir(parents=True, exist_ok=True)
command('r.Toon.DeferredVolumes 1')
command('Automation RunTests Engine.DeferredToon.DebugViewIndices')
command('ShowFlag.SelectionOutline 0')
floor_material(0)
override(True)
intensity(1)
other(1)
apply('set_override_emissive', False)
apply('set_material_occlusion_mode', unreal.DeferredToonMaterialOcclusionMode.DISABLED)
apply('set_only_tagged_reflections', False)
apply('set_reflection_style', unreal.DeferredToonReflectionStyle.NATIVE)
apply('set_reflection_detail_radius', 0)
apply('set_reflection_band_count', 4)
apply('set_reflection_band_range', .8)

# Exercise the runtime setter / reflected property contract, not only UI clamps.
for volume in volumes:
    volume.set_reflection_band_count(99)
    assert volume.get_editor_property('reflection_band_count') == 8
    volume.set_reflection_band_count(-1)
    assert volume.get_editor_property('reflection_band_count') == 2
    volume.set_reflection_detail_radius(float('nan'))
    assert volume.get_editor_property('reflection_detail_radius') == 2
    volume.set_reflection_band_range(float('inf'))
    assert volume.get_editor_property('reflection_band_range') == 1
apply('set_reflection_band_count', 4)
apply('set_reflection_detail_radius', 0)
apply('set_reflection_band_range', .8)


def style(enabled):
    apply('set_reflection_style', unreal.DeferredToonReflectionStyle.HARD_BANDS if enabled else unreal.DeferredToonReflectionStyle.NATIVE)


def tags(enabled):
    tag = unreal.Name('ToonReflection')
    for actor in actors:
        for component in actor.get_components_by_class(unreal.StaticMeshComponent):
            values = [v for v in component.get_editor_property('component_tags') if v != tag]
            if enabled and component in floors:
                values.append(tag)
            component.set_editor_property('component_tags', values)
        for component in actor.get_components_by_class(unreal.DecalComponent):
            component.set_visibility(False)


tags(False)
phases = [
    ('raw', [lambda: d(80)]),
    ('native-preview', [lambda: d(83)]),
    ('native-output', [lambda: d(0)]),
    ('native-ignored-settings', [lambda: apply('set_reflection_detail_radius', 4), lambda: apply('set_reflection_band_count', 2)]),
    ('styled-output', [lambda: style(True), lambda: apply('set_reflection_band_count', 4), lambda: apply('set_reflection_detail_radius', 0)]),
    ('native-restored', [lambda: style(False)]),
    ('raw-styled', [lambda: style(True), lambda: d(80)]),
    ('hard-preview', [lambda: d(83)]),
    ('hard-bands', [lambda: d(84)]),
    ('six-bands', [lambda: apply('set_reflection_band_count', 6)]),
    ('filtered-preview', [lambda: apply('set_reflection_band_count', 4), lambda: apply('set_reflection_detail_radius', 3), lambda: d(83)]),
    ('filtered-bands', [lambda: d(84)]),
    ('raw-exposure', [lambda: command('r.EyeAdaptation.PreExposureOverride 4'), lambda: d(80)]),
    ('hard-exposure', [lambda: apply('set_reflection_detail_radius', 0), lambda: d(83)]),
    ('band-exposure', [lambda: d(84)]),
    ('full', [lambda: command('r.EyeAdaptation.PreExposureOverride 1'), lambda: d(0), lambda: other(0), lambda: intensity(1)]),
    ('zero', [lambda: intensity(0)]),
    ('half', [lambda: intensity(.5)]),
    ('no-tags', [lambda: intensity(1), lambda: apply('set_only_tagged_reflections', True)]),
    ('tagged', [lambda: tags(True)]),
    ('tag-mask', [lambda: d(82)]),
    ('bands-intensity-zero', [lambda: d(84), lambda: intensity(0)]),
    ('disabled-native', [lambda: d(0), lambda: override(False), lambda: other(1), lambda: style(False)]),
    ('disabled-style', [lambda: style(True)]),
    ('diffuse-native', [lambda: d(40), lambda: style(False)]),
    ('diffuse-style', [lambda: style(True)]),
]
loop = loop.replace('INDIRECT_DIFFUSE_GPU_', 'REFLECTION_STYLE_GPU_').replace('INDIRECT_DIFFUSE_PHASE:', 'REFLECTION_STYLE_PHASE:')
exec(compile('\nphase = 0\n' + loop, 'reflection_style_loop', 'exec'), globals())
