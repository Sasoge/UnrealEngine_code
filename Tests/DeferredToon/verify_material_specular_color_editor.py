"""GPU transport checks for material highlight RGB; transient materials, no asset saves."""
from pathlib import Path
import unreal

source = Path(__file__).with_name('verify_direct_specular_editor.py').read_text(encoding='utf-8-sig')
exec(compile(source.split('phases = [', 1)[0], 'highlight_color_setup', 'exec'), globals())
out = Path(unreal.Paths.project_saved_dir()) / 'Automation/MaterialSpecularColor'
out.mkdir(parents=True, exist_ok=True)
assets = []


def make_material(rgb=None, parameter=False, default=False, masked=False):
    mat = unreal.new_object(unreal.Material)
    assets.append(mat)
    for prop, value in [(unreal.MaterialProperty.MP_BASE_COLOR, .25),
                        (unreal.MaterialProperty.MP_ROUGHNESS, .18),
                        (unreal.MaterialProperty.MP_SPECULAR, 1)]:
        expr = unreal.MaterialEditingLibrary.create_material_expression(mat, unreal.MaterialExpressionConstant)
        expr.set_editor_property('r', value)
        assert unreal.MaterialEditingLibrary.connect_material_property(expr, '', prop)
    if rgb is not None or default:
        node = unreal.MaterialEditingLibrary.create_material_expression(mat, unreal.MaterialExpressionToonSpecularColorOutput)
        if not default:
            kind = unreal.MaterialExpressionVectorParameter if parameter else unreal.MaterialExpressionConstant3Vector
            color = unreal.MaterialEditingLibrary.create_material_expression(mat, kind)
            color.set_editor_property('default_value' if parameter else 'constant', unreal.LinearColor(*rgb, 1))
            if parameter:
                color.set_editor_property('parameter_name', 'HighlightColor')
            assert unreal.MaterialEditingLibrary.connect_material_expressions(color, '', node, 'Color')
    if masked:
        mat.set_editor_property('blend_mode', unreal.BlendMode.BLEND_MASKED)
        uv = unreal.MaterialEditingLibrary.create_material_expression(mat, unreal.MaterialExpressionTextureCoordinate)
        mask = unreal.MaterialEditingLibrary.create_material_expression(mat, unreal.MaterialExpressionComponentMask)
        for channel in ['r', 'g', 'b', 'a']:
            mask.set_editor_property(channel, channel == 'r')
        assert unreal.MaterialEditingLibrary.connect_material_expressions(uv, '', mask, '')
        assert unreal.MaterialEditingLibrary.connect_material_property(mask, '', unreal.MaterialProperty.MP_OPACITY_MASK)
    unreal.MaterialEditingLibrary.recompile_material(mat)
    return mat


def assign(mat, components=None):
    for mesh in meshes if components is None else components:
        for slot in range(mesh.get_num_materials()):
            mesh.set_material(slot, mat)


plain = make_material()
red = make_material((1, 0, 0))
green = make_material((0, 1, 0))
black = make_material((0, 0, 0))
white = make_material(default=True)
clamped = make_material((2, -1, .25))
param = make_material((1, 0, 0), parameter=True)
masked = make_material((1, 0, 0), masked=True)
instance = unreal.MaterialLibrary.create_dynamic_material_instance(world, param)
assets.append(instance)
instance.set_vector_parameter_value('HighlightColor', unreal.LinearColor(0, 0, 1, 1))
sphere = next(a for a in actors if a.get_actor_label() == 'Sphere').get_components_by_class(unreal.StaticMeshComponent)
apply('set_enabled', True)
# Compare the native BRDF without stochastic soft-shadow sampling between captures.
command('r.Shadow.Virtual.SMRT.RayCountDirectional 0')

phases = [
    ('absent-color', [lambda: assign(plain), lambda: d(33)]),
    ('absent-valid', [lambda: d(34)]),
    ('red-color', [lambda: assign(red), lambda: d(33)]),
    ('red-valid', [lambda: d(34)]),
    ('green-color', [lambda: assign(green), lambda: d(33)]),
    ('black-color', [lambda: assign(black)]),
    ('black-valid', [lambda: d(34)]),
    ('default-white', [lambda: assign(white), lambda: d(33)]),
    ('clamped-color', [lambda: assign(clamped)]),
    ('mixed-instances', [lambda: assign(param), lambda: assign(instance, sphere)]),
    ('instance-updated', [lambda: instance.set_vector_parameter_value('HighlightColor', unreal.LinearColor(0, 1, 0, 1))]),
    ('solid-sphere-valid', [lambda: assign(plain), lambda: assign(red, sphere), lambda: d(34)]),
    ('masked-valid', [lambda: assign(masked, sphere)]),
    ('foreground-unset', [lambda: assign(red), lambda: assign(plain, sphere)]),
    ('absent-after-colored', [lambda: assign(plain)]),
    # Isolate the material BRDF comparison from shadow-cache invalidation on material swaps.
    ('native-without-node', [lambda: sun.set_cast_shadows(False), lambda: apply('set_enabled', False), lambda: d(0)]),
    ('native-repeat', []),
    ('native-with-node', [lambda: assign(red)]),
    ('bands-with-node', [lambda: sun.set_cast_shadows(True), lambda: apply('set_enabled', True), lambda: style(Style.HARD_MULTI_BAND), lambda: d(31)]),
    ('bands-without-node', [lambda: assign(plain)]),
    ('color-light-independent', [lambda: assign(red), lambda: sun.set_visibility(False), lambda: point.set_visibility(False), lambda: d(33)]),
]
exec(compile('\nphase = 0\n' + loop, 'highlight_color_loop', 'exec'), globals())
