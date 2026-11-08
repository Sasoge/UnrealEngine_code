"""Material AO must occlude every direct highlight path; transient GPU fixture."""
from pathlib import Path
import unreal

source = Path(__file__).with_name('verify_material_highlight_blend_editor.py').read_text(encoding='utf-8-sig')
exec(compile(source.split('\nphases = [', 1)[0], 'ao_highlight_setup', 'exec'), globals())
out = Path(unreal.Paths.project_saved_dir()) / 'Automation/MaterialAOSpecular'
out.mkdir(parents=True, exist_ok=True)
Mode = unreal.DeferredToonMaterialOcclusionMode

# Keep physical lighting/material inputs fixed while toggling ONLY artistic AO.
# A nonzero emissive marker also checks that AO does not darken unrelated layers.
for mat in [endpoint, plain]:
    node = unreal.MaterialEditingLibrary.create_material_expression(mat, unreal.MaterialExpressionConstant)
    node.set_editor_property('r', .25)
    assert unreal.MaterialEditingLibrary.connect_material_property(node, '', unreal.MaterialProperty.MP_AMBIENT_OCCLUSION)
    node = unreal.MaterialEditingLibrary.create_material_expression(mat, unreal.MaterialExpressionConstant3Vector)
    node.set_editor_property('constant', unreal.LinearColor(.02, .01, .03, 1))
    assert unreal.MaterialEditingLibrary.connect_material_property(node, '', unreal.MaterialProperty.MP_EMISSIVE_COLOR)
    unreal.MaterialEditingLibrary.recompile_material(mat)


def ao(mode, amount=1, cutoff=.5):
    apply('set_material_occlusion_mode', mode)
    apply('set_material_occlusion_strength', amount)
    apply('set_material_occlusion_threshold', cutoff)


apply('set_override_indirect_diffuse', True)
apply('set_indirect_diffuse_style', unreal.DeferredToonIndirectDiffuseStyle.COLOR_GRADE)
apply('set_indirect_diffuse_intensity', 0)
apply('set_override_indirect_specular', True)
apply('set_indirect_specular_intensity', 0)
apply('set_override_emissive', True)
apply('set_emissive_intensity', 0)
apply('set_indirect_occlusion_mode', unreal.DeferredToonIndirectOcclusionMode.NATIVE)
ao(Mode.DISABLED)

phases = [
    ('coverage', [lambda: d(1)]),
    ('material-valid', [lambda: d(34)]),
    ('material', [lambda: d(33)]),
    ('raw-ao', [lambda: d(14)]),
    ('mask', [lambda: d(31)]),
    ('endpoint-base', [lambda: d(0)]),
    ('endpoint-gray', [lambda: ao(Mode.GRAYSCALE)]),
    ('endpoint-gray-preview', [lambda: d(32)]),
    ('endpoint-mask', [lambda: d(31)]),
    ('endpoint-hard', [lambda: ao(Mode.HARD_TWO_TONE), lambda: d(0)]),
    ('endpoint-half', [lambda: ao(Mode.HARD_TWO_TONE, .5)]),
    ('endpoint-zero-strength', [lambda: ao(Mode.GRAYSCALE, 0)]),
    ('endpoint-neutral', [lambda: ao(Mode.HARD_TWO_TONE, 1, .25)]),
    ('endpoint-exposure', [lambda: ao(Mode.GRAYSCALE), lambda: command('r.EyeAdaptation.PreExposureOverride 4')]),
    ('fallback-base', [lambda: command('r.EyeAdaptation.PreExposureOverride 1'), lambda: assign(plain),
                       lambda: ao(Mode.DISABLED), lambda: apply('set_direct_specular_color_mode', unreal.DeferredToonDirectSpecularColorMode.FIXED_COLOR),
                       lambda: apply('set_direct_specular_color', unreal.LinearColor(.08, .04, .02, 1))]),
    ('fallback-gray', [lambda: ao(Mode.GRAYSCALE)]),
    ('fallback-hard', [lambda: ao(Mode.HARD_TWO_TONE)]),
    ('fallback-half', [lambda: ao(Mode.HARD_TWO_TONE, .5)]),
    ('native-source', [lambda: style(Style.NATIVE), lambda: d(30)]),
    ('native-base', [lambda: ao(Mode.DISABLED), lambda: apply('set_other_lighting_weight', 1), lambda: d(0)]),
    ('native-repeat', []),
    ('native-gray', [lambda: ao(Mode.GRAYSCALE)]),
    ('native-hard', [lambda: ao(Mode.HARD_TWO_TONE)]),
    ('native-half', [lambda: ao(Mode.HARD_TWO_TONE, .5)]),
    ('native-zero-strength', [lambda: ao(Mode.GRAYSCALE, 0)]),
    ('native-neutral', [lambda: ao(Mode.HARD_TWO_TONE, 1, .25)]),
    ('native-other-half-base', [lambda: ao(Mode.DISABLED), lambda: apply('set_other_lighting_weight', .5)]),
    ('native-other-half-gray', [lambda: ao(Mode.GRAYSCALE)]),
    # Retained emission must not receive AO, including while an endpoint replaces
    # part of the surface. Compare against each path's already-tested diffuse/spec.
    ('endpoint-emission-base', [lambda: assign(endpoint), lambda: style(Style.HARD_MULTI_BAND),
                               lambda: apply('set_other_lighting_weight', 0), lambda: apply('set_emissive_intensity', 1), lambda: ao(Mode.DISABLED)]),
    ('endpoint-emission-gray', [lambda: ao(Mode.GRAYSCALE)]),
    ('emission-base', [lambda: style(Style.NATIVE), lambda: palette((0, 0, 0)), lambda: ao(Mode.DISABLED)]),
    ('emission-hard', [lambda: ao(Mode.HARD_TWO_TONE)]),
    # Use the native sky environment export, not a guessed nonzero reflection.
    ('environment-source', [lambda: apply('set_emissive_intensity', 0), lambda: sky_visibility(True),
                            lambda: apply('set_indirect_specular_intensity', 1), lambda: d(80)]),
    ('environment-base', [lambda: ao(Mode.DISABLED), lambda: d(0)]),
    ('environment-hard', [lambda: ao(Mode.HARD_TWO_TONE)]),
]
loop = loop.replace('INDIRECT_DIFFUSE_GPU_', 'MATERIAL_AO_SPECULAR_GPU_').replace('INDIRECT_DIFFUSE_PHASE:', 'MATERIAL_AO_SPECULAR_PHASE:')
exec(compile('\nphase = 0\n' + loop, 'ao_highlight_loop', 'exec'), globals())
