"""Independent AO attenuates diffuse even at zero GI; transient D3D12 rendering only."""
from pathlib import Path
import unreal

exec(compile(Path(__file__).with_name('verify_ao_two_tone_editor.py').read_text(encoding='utf-8'),
             'verify_ao_two_tone_editor.py', 'exec'), globals())
out = Path(unreal.Paths.project_saved_dir()) / 'Automation/DeferredToonAOCompositeOrder'
out.mkdir(parents=True, exist_ok=True)
# HighResShot starts a fresh view. This suite tests composition, not history:
# keep spatial filtering but bypass temporal confirmation for every comparison.
command('r.Toon.DeferredVolumes.AOHysteresis 0')
command('ShowFlag.MotionBlur 0')
Style = unreal.DeferredToonIndirectDiffuseStyle

def lumen_again():
    sky_visibility(True)
    command('r.Lumen.DiffuseIndirect.Allow 1')
    for actor in actors:
        if isinstance(actor, unreal.PostProcessVolume):
            settings = actor.get_editor_property('settings')
            settings.set_editor_property('dynamic_global_illumination_method', unreal.DynamicGlobalIlluminationMethod.LUMEN)
            actor.set_editor_property('settings', settings)

def configure():
    command('r.AntiAliasingMethod 0')
    command('r.ScreenPercentage 100')
    command('r.EyeAdaptation.PreExposureOverride 1')
    isolate()
    apply('set_direct_specular_style', unreal.DeferredToonDirectSpecularStyle.NATIVE)
    apply('set_override_indirect_specular', False)
    apply('set_override_emissive', False)
    mode(Mode.HARD_TWO_TONE)
    threshold(.8)
    apply('set_indirect_diffuse_style', Style.COLOR_GRADE)
    apply('set_indirect_diffuse_color', unreal.LinearColor(.3, .1, .05, 1))
    apply('set_indirect_diffuse_dark_color', unreal.LinearColor(.04, .08, .25, 1))
    apply('set_indirect_diffuse_color_replace_weight', 1)

def direct_color(rgb=(.08, .03, .01)):
    for v in volumes:
        bands = list(v.get_editor_property('light_bands'))
        for band in bands:
            band.set_editor_property('color', unreal.LinearColor(*rgb, 1))
        v.set_light_bands(bands)

for provider, select in [('lumen', lumen_again), ('sky', sky_only)]:
    prefix = provider + '-order-'
    phases.extend([
        (prefix+'valid', [select, configure, lambda:d(53)]),
        (prefix+'mask', [lambda:d(51)]),
        (prefix+'replace-before', [lambda:strength(0), lambda:d(0)]),
        (prefix+'replace-hard', [lambda:strength(1)]),
        (prefix+'replace-half', [lambda:strength(.5)]),
        (prefix+'dark-before', [lambda:apply('set_indirect_diffuse_style', Style.TWO_TONE),
                               lambda:apply('set_indirect_diffuse_threshold',1e6), lambda:strength(0)]),
        (prefix+'dark-hard', [lambda:strength(1)]),
        (prefix+'dark-half', [lambda:strength(.5)]),
        (prefix+'band-before', [lambda:apply('set_indirect_diffuse_threshold',.1), lambda:strength(0), lambda:d(42)]),
        (prefix+'band-hard', [lambda:strength(1)]),
        (prefix+'direct-before', [direct_color, lambda:apply('set_indirect_diffuse_intensity',0), lambda:strength(0), lambda:d(0)]),
        (prefix+'direct-only', [lambda:strength(1)]),
        (prefix+'direct-half', [lambda:strength(.5)]),
        (prefix+'direct-no-override', [lambda:strength(1), lambda:apply('set_override_indirect_diffuse',False)]),
        (prefix+'direct-mask', [lambda:d(51)]),
        (prefix+'composite-before', [lambda:d(0), lambda:apply('set_override_indirect_diffuse',True), lambda:apply('set_indirect_diffuse_intensity',1),
                                    lambda:apply('set_indirect_diffuse_style',Style.COLOR_GRADE), lambda:strength(0)]),
        (prefix+'composite-hard', [lambda:strength(1)]),
        # Diffuse is zero; retained non-diffuse residuals must not be multiplied by AO.
        (prefix+'residual-before', [lambda:direct_color((0,0,0)), lambda:apply('set_indirect_diffuse_intensity',0),
                                    lambda:apply('set_other_lighting_weight',1), lambda:strength(0)]),
        (prefix+'residual-hard', [lambda:strength(1)]),
        # Test explicitly extracted environment reflection as well as the native residual.
        (prefix+'reflection-before', [lambda:apply('set_override_indirect_specular',True),
                                      lambda:apply('set_indirect_specular_intensity',2), lambda:strength(0)]),
        (prefix+'reflection-hard', [lambda:strength(1)]),
    ])
phases.extend([
    ('order-missing-valid', [direct_color, lambda:sky_visibility(False), lambda:d(53)]),
    ('order-missing-hard', [lambda:d(0)]),
    ('order-missing-native', [lambda:mode(Mode.NATIVE)]),
])
