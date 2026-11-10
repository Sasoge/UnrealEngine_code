"""Uniform environment regression for view-dependent two-tone false boundaries.

Run on /Game/NewMap, with -reflectiontwotone and optionally -indirectsplitsm5.
Imports an unsaved transient test cubemap and creates unsaved fixture materials.
Regular PIE screenshots, no Computer Use and no HighResShot history resets.
"""
from pathlib import Path
import math
import time
import unreal

classifier_capture_source = Path(__file__).with_name('verify_reflection_temporal_editor.py').read_text(encoding='utf-8-sig')
setup, tail = classifier_capture_source.split('\nphases = [', 1)
setup = setup.replace('level.editor_request_begin_play()', 'pass')
exec(compile(setup, 'classifier_setup', 'exec'), globals())
out = Path(unreal.Paths.project_saved_dir()) / ('Automation/ReflectionClassifier' + ('Sky' if sm5 else 'Lumen') + '-' + time.strftime('%H%M%S'))
out.mkdir(parents=True, exist_ok=True)
unreal.log('REFLECTION_CLASSIFIER_OUTPUT: ' + str(out))

# Constant 0.5 linear radiance in all six directions. RGBE .5 = 128*2^(128-136).
# Width below 8 uses the uncompressed Radiance stream supported by TextureFactory.
hdr = out / 'uniform.hdr'
hdr.write_bytes(b'#?RADIANCE\nFORMAT=32-bit_rle_rgbe\n\n-Y 2 +X 4\n' + bytes([128, 128, 128, 128]) * 8)
task = unreal.AssetImportTask()
task.set_editor_property('filename', str(hdr.resolve()))
task.set_editor_property('destination_path', '/Game/__TransientReflectionRegression')
task.set_editor_property('destination_name', 'UniformSky')
task.set_editor_property('automated', True)
task.set_editor_property('save', False)
unreal.AssetToolsHelpers.get_asset_tools().import_asset_tasks([task])
cube = unreal.load_asset(task.get_editor_property('imported_object_paths')[0])
assert isinstance(cube, unreal.TextureCube), type(cube)

for a in actors:
    for c in a.get_components_by_class(unreal.StaticMeshComponent):
        c.set_visibility(False)
    for c in a.get_components_by_class(unreal.DecalComponent):
        c.set_visibility(False)
    for c in a.get_components_by_class(unreal.SkyLightComponent):
        c.set_real_time_capture(False)
        c.set_editor_property('source_type', unreal.SkyLightSourceType.SLS_SPECIFIED_CUBEMAP)
        c.set_editor_property('lower_hemisphere_is_black', False)
        c.set_cubemap(cube)
        c.set_intensity(1)

actor_system = unreal.get_editor_subsystem(unreal.EditorActorSubsystem)
fixture = actor_system.spawn_actor_from_class(unreal.StaticMeshActor, unreal.Vector(0, 0, 2000))
fixture.set_actor_label('ReflectionClassifierPlane')
fixture.static_mesh_component.set_static_mesh(unreal.load_asset('/Engine/BasicShapes/Plane'))
fixture.set_actor_scale3d(unreal.Vector(1000, 1000, 1))
fixture_materials = []
for specular, model in [(0.25, unreal.MaterialShadingModel.MSM_DEFAULT_LIT), (1, unreal.MaterialShadingModel.MSM_DEFAULT_LIT), (0.25, unreal.MaterialShadingModel.MSM_CLEAR_COAT)]:
    mat = unreal.new_object(unreal.Material)
    mat.set_editor_property('shading_model', model)
    for prop, value in [(unreal.MaterialProperty.MP_BASE_COLOR, .2), (unreal.MaterialProperty.MP_METALLIC, 0),
                        (unreal.MaterialProperty.MP_ROUGHNESS, .02), (unreal.MaterialProperty.MP_SPECULAR, specular)]:
        expr = unreal.MaterialEditingLibrary.create_material_expression(mat, unreal.MaterialExpressionConstant)
        expr.set_editor_property('r', value)
        unreal.MaterialEditingLibrary.connect_material_property(expr, '', prop)
    unreal.MaterialEditingLibrary.recompile_material(mat)
    fixture_materials.append(mat)
fixture.static_mesh_component.set_material(0, fixture_materials[0])
for v in volumes:
    v.set_box_extent(unreal.Vector(100000, 100000, 100000))
    v.set_reflection_two_tone_threshold(.25)
    v.set_reflection_detail_radius(2)
position = unreal.Vector(-600, 0, 2200)
rotation = unreal.MathLibrary.find_look_at_rotation(position, unreal.Vector(0, 0, 2000))
cam = next(a for a in actor_system.get_all_level_actors() if a.get_actor_label() == 'ToonReflectionTemporalCamera')
cam.set_actor_location_and_rotation(position, rotation, False, True)
level.editor_request_begin_play()


def configure():
    for c in ['r.DistanceFieldAO 0', 'r.AmbientOcclusionLevels 0', 'r.Lumen.Reflections.ScreenTraces 0']:
        cmd(c)
    set_values(reflection_two_tone_threshold=.25, reflection_detail_radius=2)
    stable(False)
    debug(84)


def set_values(**values):
    for v in game_volumes:
        for key, value in values.items():
            getattr(v, 'set_' + key)(value)


def material(index):
    a = next(a for a in unreal.GameplayStatics.get_all_actors_of_class(world, unreal.StaticMeshActor)
             if a.get_actor_label() == 'ReflectionClassifierPlane')
    a.static_mesh_component.set_material(0, fixture_materials[index])


def angle(steep):
    global position, rotation
    position = unreal.Vector(-300, 0, 2600) if steep else unreal.Vector(-600, 0, 2200)
    rotation = unreal.MathLibrary.find_look_at_rotation(position, unreal.Vector(0, 0, 2000))
    pose(0)


phases = [
    ('shallow-mask', 1, configure, False),
    ('shallow-raw', 1, lambda: debug(80), False),
    ('shallow-lit', 1, lambda: debug(83), False),
    ('steep-mask', 1, lambda: (angle(True), debug(84)), False),
    ('steep-raw', 1, lambda: debug(80), False),
    ('steep-lit', 1, lambda: debug(83), False),
    ('high-f0-mask', 1, lambda: (material(1), debug(84)), False),
    ('high-f0-raw', 1, lambda: debug(80), False),
    ('stable-mask', 1, lambda: (stable(True), debug(84)), False),
    ('dark-mask', 1, lambda: (stable(False), set_values(reflection_two_tone_threshold=2)), False),
    ('dark-color', 1, lambda: (debug(83), set_values(reflection_dark_color=unreal.LinearColor(.1, .2, .3, 1))), False),
    ('dark-white', 1, lambda: set_values(reflection_dark_color=unreal.LinearColor(1, 1, 1, 1)), False),
    ('dark-stable', 1, lambda: (stable(True), set_values(reflection_dark_color=unreal.LinearColor(.1, .2, .3, 1))), False),
    ('exposure-dark', 1, lambda: cmd('r.EyeAdaptation.PreExposureOverride 4'), False),
    ('exposure-mask', 1, lambda: (debug(84), set_values(reflection_two_tone_threshold=.25)), False),
    ('clearcoat-raw', 1, lambda: (cmd('r.EyeAdaptation.PreExposureOverride 1'), material(2), debug(80)), False),
    ('clearcoat-styled', 1, lambda: (debug(83), set_values(reflection_two_tone_threshold=2)), False),
    ('native-raw', 1, lambda: (material(0), debug(80)), False),
    ('native-styled', 1, lambda: (debug(83), set_values(reflection_style=unreal.DeferredToonReflectionStyle.NATIVE)), False),
]
# Reuse the well-tested PIE capture lifecycle, not the earlier phases.
loop = classifier_capture_source.split('\ndef finish(ok, reason):', 1)[1]
exec(compile('\ndef finish(ok, reason):' + loop, 'classifier_capture_loop', 'exec'), globals())
