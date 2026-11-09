"""Tagged puddle coverage and reflection composition; transient materials/actors, no saves."""
from pathlib import Path
import unreal

source = Path(__file__).with_name('verify_indirect_specular_control_editor.py').read_text(encoding='utf-8-sig')
exec(compile(source.split('\nphases = [', 1)[0], 'decal_receiver_setup', 'exec'), globals())
out = Path(unreal.Paths.project_saved_dir()) / ('Automation/ReflectionDecalsSky' if sm5 else 'Automation/ReflectionDecalsLumen')
if '-reflectionstyle' in unreal.SystemLibrary.get_command_line().lower():
    out = out.with_name(out.name + 'Styled')
    apply('set_reflection_style', unreal.DeferredToonReflectionStyle.HARD_BANDS)
    apply('set_reflection_detail_radius', 2)
    apply('set_reflection_band_count', 4)
    apply('set_reflection_band_range', .8)
out.mkdir(parents=True, exist_ok=True)
apply('set_material_occlusion_mode', unreal.DeferredToonMaterialOcclusionMode.DISABLED)
apply('set_override_emissive', False)
apply('set_only_tagged_reflections', True)
override(True)
intensity(1)
other(1)
floor_material(0)
tag = unreal.Name('ToonReflection')


def tags(components, enabled):
    for component in components:
        values = [v for v in component.get_editor_property('component_tags') if v != tag]
        if enabled:
            values.append(tag)
        component.set_editor_property('component_tags', values)


for actor in actors:
    tags(actor.get_components_by_class(unreal.SceneComponent), False)
    actor.set_editor_property('tags', [v for v in actor.get_editor_property('tags') if v != tag])
    for component in actor.get_components_by_class(unreal.DecalComponent):
        component.set_visibility(False)

# Material opacity deliberately has a hole, a curved boundary, and a 35% region.
# A second material provides the projected box as a geometric reference.
decal_materials = []
for shaped in (True, False):
    mat = unreal.new_object(unreal.Material)
    mat.set_editor_property('blend_mode', unreal.BlendMode.BLEND_TRANSLUCENT)
    mat.set_editor_property('material_domain', unreal.MaterialDomain.MD_DEFERRED_DECAL)
    for prop, value in [(unreal.MaterialProperty.MP_BASE_COLOR, .8),
                        (unreal.MaterialProperty.MP_METALLIC, 1),
                        (unreal.MaterialProperty.MP_ROUGHNESS, .02)]:
        expr = unreal.MaterialEditingLibrary.create_material_expression(mat, unreal.MaterialExpressionConstant)
        expr.set_editor_property('r', value)
        unreal.MaterialEditingLibrary.connect_material_property(expr, '', prop)
    uv = unreal.MaterialEditingLibrary.create_material_expression(mat, unreal.MaterialExpressionTextureCoordinate)
    amount = unreal.MaterialEditingLibrary.create_material_expression(mat, unreal.MaterialExpressionScalarParameter)
    amount.set_editor_property('parameter_name', 'Coverage')
    amount.set_editor_property('default_value', 1)
    custom = unreal.MaterialEditingLibrary.create_material_expression(mat, unreal.MaterialExpressionCustom)
    custom_inputs = []
    for name in ('UV', 'Amount'):
        custom_input = unreal.CustomInput()
        custom_input.set_editor_property('input_name', name)
        custom_inputs.append(custom_input)
    custom.set_editor_property('inputs', custom_inputs)
    custom.set_editor_property('output_type', unreal.CustomMaterialOutputType.CMOT_FLOAT1)
    custom.set_editor_property('code', '''
float2 p = (UV - .5) * 2;
float2 h = p - float2(.35, 0);
return step(dot(p,p), .8) * step(.035, dot(h,h)) * lerp(.35, 1.0, step(0.0, p.x)) * Amount;
''' if shaped else 'return Amount;')
    assert unreal.MaterialEditingLibrary.connect_material_expressions(uv, '', custom, 'UV')
    assert unreal.MaterialEditingLibrary.connect_material_expressions(amount, '', custom, 'Amount')
    assert unreal.MaterialEditingLibrary.connect_material_property(custom, '', unreal.MaterialProperty.MP_OPACITY)
    unreal.MaterialEditingLibrary.recompile_material(mat)
    decal_materials.append(mat)

floor_bounds = [unreal.SystemLibrary.get_component_bounds(c) for c in floors]
floor_top = max(origin.z + extent.z for origin, extent, radius in floor_bounds)
position = unreal.Vector(target.x, target.y, floor_top + 3)
actor_subsystem = unreal.get_editor_subsystem(unreal.EditorActorSubsystem)
decal_actor = actor_subsystem.spawn_actor_from_class(unreal.DecalActor, position, unreal.Rotator(-90, 0, 0))
decal = decal_actor.get_component_by_class(unreal.DecalComponent)
decal.set_world_rotation(unreal.Rotator(pitch=-90, yaw=0, roll=0), False, False)
decal.set_editor_property('decal_size', unreal.Vector(15, 250, 300))
decal.set_editor_property('fade_screen_size', 0)
decal.set_decal_material(decal_materials[0])
# The parent is newly compiled and transient. Create its MID after the initial
# rendering warmup, so its render proxy inherits the ready parent shader map.
dynamic = None


def init_dynamic():
    global dynamic
    dynamic = decal.create_dynamic_material_instance()
    assert dynamic
    dynamic.set_scalar_parameter_value('Coverage', 1)


unreal.log('REFLECTION_DECALS_FIXTURE: target=' + str(target) + ' floor_top=' + str(floor_top))
unreal.log('REFLECTION_DECALS_TRANSFORM: ' + str(decal.get_world_transform()))


def receive(enabled):
    for component in floors:
        component.set_editor_property('receives_decals', enabled)


def box_material(enabled):
    decal.set_decal_material(decal_materials[1] if enabled else dynamic)


def moved_out(enabled):
    decal.set_world_location(position + unreal.Vector(0, 0, 800) if enabled else position, False, False)


overlap_actor = None


def add_overlap():
    global overlap_actor
    overlap_actor = actor_subsystem.spawn_actor_from_class(unreal.DecalActor, position)
    component = overlap_actor.get_component_by_class(unreal.DecalComponent)
    component.set_world_rotation(unreal.Rotator(pitch=-90, yaw=0, roll=0), False, False)
    component.set_editor_property('decal_size', unreal.Vector(15, 250, 300))
    component.set_editor_property('fade_screen_size', 0)
    component.set_decal_material(dynamic)
    tags([component], True)


phases = [
    ('untagged', [lambda: d(82)]),
    ('actor-tag-only', [lambda: decal_actor.set_editor_property('tags', [tag])]),
    ('decal-shape', [lambda: tags([decal], True)]),
    ('decal-mid', [init_dynamic]),
    ('decal-untagged-again', [lambda: tags([decal], False)]),
    ('decal-retagged', [lambda: tags([decal], True)]),
    ('decal-overlap', [add_overlap]),
    ('decal-overlap-removed', [lambda: actor_subsystem.destroy_actor(overlap_actor)]),
    ('decal-box', [lambda: box_material(True)]),
    ('decal-half-opacity', [lambda: box_material(False), lambda: dynamic.set_scalar_parameter_value('Coverage', .5)]),
    ('decal-zero-opacity', [lambda: dynamic.set_scalar_parameter_value('Coverage', 0)]),
    ('decal-hidden', [lambda: dynamic.set_scalar_parameter_value('Coverage', 1), lambda: decal.set_visibility(False)]),
    ('receiver-disabled', [lambda: decal.set_visibility(True), lambda: receive(False)]),
    ('out-of-projection', [lambda: receive(True), lambda: moved_out(True)]),
    ('decal-restored', [lambda: moved_out(False)]),
    ('mesh-plus-decal', [lambda: tags(floors, True)]),
    ('mesh-only', [lambda: tags([decal], False)]),
    ('raw-tagged', [lambda: tags(floors, False), lambda: tags([decal], True), lambda: d(80)]),
    ('raw-untagged', [lambda: tags([decal], False)]),
    ('full-reference', [lambda: d(0), lambda: apply('set_only_tagged_reflections', False)]),
    ('decal-filtered', [lambda: tags([decal], True), lambda: apply('set_only_tagged_reflections', True)]),
    ('none-filtered', [lambda: tags([decal], False)]),
    ('zero-reference', [lambda: apply('set_only_tagged_reflections', False), lambda: intensity(0)]),
    ('other-zero-full', [lambda: other(0), lambda: intensity(1)]),
    ('other-zero-filtered', [lambda: tags([decal], True), lambda: apply('set_only_tagged_reflections', True)]),
    ('other-zero-reference', [lambda: apply('set_only_tagged_reflections', False), lambda: intensity(0)]),
    ('ao-untagged', [lambda: tags([decal], False), lambda: d(14)]),
    ('ao-tagged', [lambda: tags([decal], True)]),
    ('emissive-tagged', [lambda: d(90)]),
    ('emissive-untagged', [lambda: tags([decal], False)]),
    ('final-removed-tag', [lambda: d(82)]),
]
loop = loop.replace('INDIRECT_DIFFUSE_GPU_', 'REFLECTION_DECALS_GPU_').replace('INDIRECT_DIFFUSE_PHASE:', 'REFLECTION_DECALS_PHASE:')
exec(compile('\nphase = 0\n' + loop, 'decal_receiver_loop', 'exec'), globals())
