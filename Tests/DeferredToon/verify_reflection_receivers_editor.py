"""Receiver tags, reflection composition and signed AO/emission metadata. No user asset saves."""
from pathlib import Path
import unreal

source = Path(__file__).with_name('verify_indirect_specular_control_editor.py').read_text(encoding='utf-8-sig')
exec(compile(source.split('\nphases = [', 1)[0], 'receiver_setup', 'exec'), globals())
out = Path(unreal.Paths.project_saved_dir()) / ('Automation/ReflectionReceiversSky' if sm5 else 'Automation/ReflectionReceiversLumen')
out.mkdir(parents=True, exist_ok=True)
apply('set_material_occlusion_mode', unreal.DeferredToonMaterialOcclusionMode.DISABLED)
apply('set_override_emissive', False)
apply('set_only_tagged_reflections', False)
floor_material(0)
command('Automation RunTests Engine.DeferredToon.DebugViewIndices')

sphere = next(c for a in actors if a.get_actor_label() == 'Sphere' for c in a.get_components_by_class(unreal.StaticMeshComponent))
cube = next(c for a in actors if a.get_actor_label() == 'Cube' for c in a.get_components_by_class(unreal.StaticMeshComponent))
tag = unreal.Name('ToonReflection')


def tags(components, enabled):
    # Exercise the same editor property-change notification as Details, not a render-state workaround.
    for component in components:
        values = [v for v in component.get_editor_property('component_tags') if v != tag]
        if enabled:
            values.append(tag)
        component.set_editor_property('component_tags', values)


def actor_tags(enabled):
    for component in floors:
        actor = component.get_owner()
        values = [v for v in actor.get_editor_property('tags') if v != tag]
        if enabled:
            values.append(tag)
        actor.set_editor_property('tags', values)


tags(floors + [sphere, cube], False)
actor_tags(False)
metadata_material = unreal.new_object(unreal.Material)
for prop, value in [(unreal.MaterialProperty.MP_AMBIENT_OCCLUSION, .25),
                    (unreal.MaterialProperty.MP_ROUGHNESS, .25),
                    (unreal.MaterialProperty.MP_BASE_COLOR, .2)]:
    expr = unreal.MaterialEditingLibrary.create_material_expression(metadata_material, unreal.MaterialExpressionConstant)
    expr.set_editor_property('r', value)
    unreal.MaterialEditingLibrary.connect_material_property(expr, '', prop)
expr = unreal.MaterialEditingLibrary.create_material_expression(metadata_material, unreal.MaterialExpressionConstant3Vector)
expr.set_editor_property('constant', unreal.LinearColor(.15, .05, .025, 1))
unreal.MaterialEditingLibrary.connect_material_property(expr, '', unreal.MaterialProperty.MP_EMISSIVE_COLOR)
unreal.MaterialEditingLibrary.recompile_material(metadata_material)
materials.append(metadata_material)


def metadata_floor():
    for component in floors:
        for slot in range(component.get_num_materials()):
            component.set_material(slot, metadata_material)


nanite_asset = '/Game/__CodexReceiverValidation/Cube'
created_nanite = False
original_mesh = cube.get_editor_property('static_mesh')


def nanite():
    global created_nanite
    assert not unreal.EditorAssetLibrary.does_asset_exist(nanite_asset)
    mesh = unreal.EditorAssetLibrary.duplicate_asset(original_mesh.get_path_name(), nanite_asset)
    assert mesh
    created_nanite = True
    subsystem = unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    settings = subsystem.get_nanite_settings(mesh)
    settings.set_editor_property('enabled', True)
    subsystem.set_nanite_settings(mesh, settings, True)
    cube.set_static_mesh(mesh)
    cube.set_material(0, metadata_material)
    tags([cube], True)


def cleanup_receivers():
    if created_nanite:
        cube.set_static_mesh(original_mesh)
        assert unreal.EditorAssetLibrary.delete_asset(nanite_asset)


phases = [
    ('no-tags', [lambda: d(82)]),
    ('actor-tags-only', [lambda: actor_tags(True)]),
    ('floor-tags', [lambda: tags(floors, True)]),
    ('raw-tagged', [lambda: d(80)]),
    ('full-tagged', [lambda: d(0), lambda: override(True), lambda: intensity(1), lambda: other(1)]),
    ('filtered-tagged', [lambda: apply('set_only_tagged_reflections', True)]),
    ('filtered-none', [lambda: tags(floors, False)]),
    ('zero-reference', [lambda: apply('set_only_tagged_reflections', False), lambda: intensity(0)]),
    ('full-untagged', [lambda: intensity(1)]),
    ('raw-untagged', [lambda: d(80)]),
    ('other-zero-full', [lambda: d(0), lambda: other(0), lambda: tags(floors, True)]),
    ('other-zero-filtered', [lambda: apply('set_only_tagged_reflections', True)]),
    ('other-zero-none', [lambda: tags(floors, False)]),
    ('other-zero-reference', [lambda: apply('set_only_tagged_reflections', False), lambda: intensity(0)]),
    ('metadata-ao-untagged', [metadata_floor, lambda: d(14)]),
    ('metadata-ao-tagged', [lambda: tags(floors, True)]),
    ('metadata-valid-tagged', [lambda: d(16)]),
    ('metadata-emission-tagged', [lambda: d(90)]),
    ('metadata-emission-untagged', [lambda: tags(floors, False)]),
    ('metadata-output-untagged', [lambda: d(0), lambda: other(1), lambda: intensity(1),
                                  lambda: apply('set_override_emissive', True),
                                  lambda: apply('set_emissive_intensity', .5),
                                  lambda: apply('set_material_occlusion_mode', unreal.DeferredToonMaterialOcclusionMode.GRAYSCALE),
                                  lambda: apply('set_material_occlusion_strength', 1)]),
    ('metadata-output-tagged', [lambda: tags(floors, True)]),
    ('removed-tags', [lambda: tags(floors, False), lambda: d(82)]),
]
if not sm5:
    phases += [
        ('nanite-tag', [nanite]),
        ('nanite-ao', [lambda: d(14)]),
        ('nanite-emission', [lambda: d(90)]),
        ('nanite-remove-tag', [lambda: tags([cube], False), lambda: d(82)]),
    ]
loop = loop.replace('unreal.unregister_slate_post_tick_callback(handle)',
                    'cleanup_receivers()\n            unreal.unregister_slate_post_tick_callback(handle)', 1)
loop = loop.replace('INDIRECT_DIFFUSE_GPU_', 'REFLECTION_RECEIVERS_GPU_').replace('INDIRECT_DIFFUSE_PHASE:', 'REFLECTION_RECEIVERS_PHASE:')
loop = loop.replace("        unreal.log_error('REFLECTION_RECEIVERS_GPU_FAILED: ' + str(exc))",
                    "        unreal.log_error('REFLECTION_RECEIVERS_GPU_FAILED: ' + str(exc))\n        cleanup_receivers()")
exec(compile('\nphase = 0\n' + loop, 'receiver_loop', 'exec'), globals())
