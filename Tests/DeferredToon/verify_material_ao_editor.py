"""Material-input AO: transient materials, no scene/material asset saves."""
from pathlib import Path
import unreal

source = Path(__file__).with_name('verify_indirect_diffuse_editor.py').read_text(encoding='utf-8-sig')
setup, loop = source.split('\nphase = 0\n', 1)
exec(compile(setup, 'material_ao_setup', 'exec'), globals())
out = Path(unreal.Paths.project_saved_dir()) / 'Automation/DeferredToonMaterialAO'
out.mkdir(parents=True, exist_ok=True)
Mode = unreal.DeferredToonMaterialOcclusionMode
for cmd in ['gamma 1', 'r.AntiAliasingMethod 0', 'r.ScreenPercentage 100',
            'ShowFlag.Tonemapper 0', 'ShowFlag.Bloom 0', 'ShowFlag.MotionBlur 0']:
    command(cmd)

def d(index):
    debug(unreal.DeferredToonDebugView.CONSOLE_GLOBAL)
    command('r.Toon.DeferredVolumes.DebugView ' + str(index))

def mode(value):
    apply('set_material_occlusion_mode', value)

def strength(value):
    apply('set_material_occlusion_strength', value)

def threshold(value):
    apply('set_material_occlusion_threshold', value)

materials = []
def material(ao, unlit=False, mask=None, emission=(.2, .06, .02)):
    mat = unreal.new_object(unreal.Material)
    mat.set_editor_property('shading_model', unreal.MaterialShadingModel.MSM_UNLIT if unlit else unreal.MaterialShadingModel.MSM_DEFAULT_LIT)
    for value, prop in [(ao, unreal.MaterialProperty.MP_AMBIENT_OCCLUSION),
                        (.8, unreal.MaterialProperty.MP_ROUGHNESS)]:
        if value is not None:
            node = unreal.MaterialEditingLibrary.create_material_expression(mat, unreal.MaterialExpressionConstant)
            node.set_editor_property('r', value)
            assert unreal.MaterialEditingLibrary.connect_material_property(node, '', prop)
    for rgb, prop in [(emission, unreal.MaterialProperty.MP_EMISSIVE_COLOR),
                      ((.4, .4, .4), unreal.MaterialProperty.MP_BASE_COLOR)]:
        node = unreal.MaterialEditingLibrary.create_material_expression(mat, unreal.MaterialExpressionConstant3Vector)
        node.set_editor_property('constant', unreal.LinearColor(*rgb, 1))
        assert unreal.MaterialEditingLibrary.connect_material_property(node, '', prop)
    if mask is not None:
        mat.set_editor_property('blend_mode', unreal.BlendMode.BLEND_MASKED)
        node = unreal.MaterialEditingLibrary.create_material_expression(mat, unreal.MaterialExpressionConstant)
        node.set_editor_property('r', mask)
        assert unreal.MaterialEditingLibrary.connect_material_property(node, '', unreal.MaterialProperty.MP_OPACITY_MASK)
    unreal.MaterialEditingLibrary.recompile_material(mat)
    materials.append(mat)
    return mat

sphere = next(c for a in actors if a.get_actor_label() == 'Sphere' for c in a.get_components_by_class(unreal.StaticMeshComponent))
cube = next(c for a in actors if a.get_actor_label() == 'Cube' for c in a.get_components_by_class(unreal.StaticMeshComponent))
mats = {value: material(value) for value in [0, .25, .5, 1, None]}
unlit = material(0, unlit=True)
masked_on, masked_off = material(.25, mask=1), material(.25, mask=0)
sphere.set_material(0, mats[.25])
cube.set_material(0, material(.5, emission=(.03, .3, .06)))

def diffuse_color(rgb):
    for v in volumes:
        bands = list(v.get_editor_property('light_bands'))
        for band in bands:
            band.set_editor_property('color', unreal.LinearColor(*rgb, 1))
        v.set_light_bands(bands)

# Isolate constant graded diffuse, even with indirect lighting completely disabled.
diffuse_color((.4, .2, .1))
apply('set_lit_color_replace_weight', 1)
apply('set_shadow_color_replace_weight', 1)
apply('set_other_lighting_weight', 0)
apply('set_override_indirect_diffuse', True)
apply('set_indirect_diffuse_style', unreal.DeferredToonIndirectDiffuseStyle.COLOR_GRADE)
apply('set_indirect_diffuse_intensity', 0)
apply('set_indirect_occlusion_mode', unreal.DeferredToonIndirectOcclusionMode.NATIVE)
apply('set_override_emissive', True)
apply('set_emissive_intensity', 0)
apply('set_override_indirect_specular', True)
apply('set_indirect_specular_intensity', 0)
apply('set_direct_specular_style', unreal.DeferredToonDirectSpecularStyle.NATIVE)
assert all(v.get_editor_property('material_occlusion_mode') == Mode.DISABLED for v in volumes), 'new controls must default disabled'

phases = [
    ('emission', [lambda: d(90)]),
    ('valid', [lambda: d(16)]),
    ('raw-quarter', [lambda: d(14)]),
    ('raw-local', [lambda: debug(unreal.DeferredToonDebugView.MATERIAL_AO)]),
    ('raw-zero', [lambda: sphere.set_material(0, mats[0])]),
    ('raw-half', [lambda: sphere.set_material(0, mats[.5])]),
    ('raw-one', [lambda: sphere.set_material(0, mats[1])]),
    ('raw-unconnected', [lambda: sphere.set_material(0, mats[None])]),
    ('disabled', [lambda: sphere.set_material(0, mats[.25]), lambda: d(0)]),
    ('gray', [lambda: mode(Mode.GRAYSCALE)]),
    ('gray-half-strength', [lambda: strength(.5)]),
    ('zero-strength', [lambda: strength(0)]),
    ('hard', [lambda: strength(1), lambda: threshold(.5), lambda: mode(Mode.HARD_TWO_TONE)]),
    ('hard-mask', [lambda: d(15)]),
    ('hard-half-strength', [lambda: strength(.5), lambda: d(0)]),
    ('threshold-equality', [lambda: strength(1), lambda: threshold(.25), lambda: d(15)]),
    ('raw-sky', [sky_only, lambda: d(14)]),
    ('raw-no-sky', [lambda: sky_visibility(False)]),
    ('raw-exposure', [lambda: command('r.EyeAdaptation.PreExposureOverride .25')]),
    ('masked-on', [lambda: command('r.EyeAdaptation.PreExposureOverride 1'), lambda: sphere.set_material(0, masked_on)]),
    ('masked-off-valid', [lambda: sphere.set_material(0, masked_off), lambda: d(16)]),
    ('unlit-valid', [lambda: sphere.set_material(0, unlit)]),
    ('unlit-emission', [lambda: d(90)]),
    # Exclude self-emission from artistic AO, including a fully black material AO input.
    ('emission-output-before', [lambda: sphere.set_material(0, mats[0]), lambda: diffuse_color((0,0,0)),
                                lambda: apply('set_emissive_intensity',1), lambda: mode(Mode.DISABLED), lambda: d(0)]),
    ('emission-output-after', [lambda: mode(Mode.HARD_TWO_TONE), lambda: threshold(.5)]),
    # Material AO alone must extract native indirect diffuse from the residual,
    # even when the artist has not enabled independent indirect color grading.
    ('gi-valid', [sky_only, lambda: diffuse_color((0,0,0)), lambda: sphere.set_material(0, mats[.25]), lambda: sky_visibility(True),
                  lambda: apply('set_emissive_intensity',0), lambda: apply('set_other_lighting_weight',1),
                  lambda: apply('set_indirect_diffuse_intensity',1),
                  lambda: apply('set_direct_specular_style',unreal.DeferredToonDirectSpecularStyle.HARD_SINGLE_BAND),
                  lambda: apply('set_direct_specular_threshold',1e6), lambda: mode(Mode.GRAYSCALE), lambda: d(41)]),
    ('gi-raw', [lambda: d(40)]),
    ('gi-explicit', [lambda: d(0)]),
    ('gi-implicit', [lambda: apply('set_override_indirect_diffuse',False)]),
]
if '-materialaogionly' in unreal.SystemLibrary.get_command_line().lower():
    phases = phases[-4:]
loop = loop.replace('INDIRECT_DIFFUSE_GPU_', 'MATERIAL_AO_GPU_').replace('INDIRECT_DIFFUSE_PHASE:', 'MATERIAL_AO_PHASE:')
exec(compile('\nphase = 0\n' + loop, 'material_ao_loop', 'exec'), globals())
