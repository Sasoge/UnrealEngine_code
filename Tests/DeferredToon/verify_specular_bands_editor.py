"""Render hard highlight levels with the existing transient native-light fixture."""
from pathlib import Path
import unreal
source=Path(__file__).with_name('verify_direct_specular_editor.py').read_text(encoding='utf-8-sig')
exec(compile(source.split('phases = [',1)[0], 'specular_band_setup', 'exec'), globals())
out=Path(unreal.Paths.project_saved_dir())/'Automation/SpecularBands'
out.mkdir(parents=True,exist_ok=True)
def bands(entries):
    values=[]
    for threshold,level in entries:
        b=unreal.DeferredToonSpecularBand()
        b.set_editor_property('min_highlight',threshold)
        b.set_editor_property('output_level',level)
        values.append(b)
    apply('set_direct_specular_bands',values)
style(Style.HARD_MULTI_BAND)
phases=[
 ('levels', [lambda:bands([(0.02,.3),(.1,.6),(.5,1)]),lambda:d(31)]),
 ('sorted', [lambda:bands([(.5,1),(.02,.3),(.1,.6)])]),
 ('exposure', [lambda:command('r.EyeAdaptation.PreExposureOverride 4')]),
 ('intensity', [lambda:command('r.EyeAdaptation.PreExposureOverride 1'),lambda:intensity(3)]),
 ('zero-light', [lambda:sun.set_visibility(False),lambda:point.set_visibility(False)]),
 ('empty', [lambda:sun.set_visibility(True),lambda:bands([]),lambda:threshold(.1)]),
 ('single', [lambda:style(Style.HARD_SINGLE_BAND)]),
 ('styled-multi', [lambda:style(Style.HARD_MULTI_BAND),lambda:bands([(.02,.3),(.1,.6),(.5,1)]),lambda:intensity(1),lambda:d(32)]),
]
exec(compile('\nphase = 0\n'+loop,'specular_band_loop','exec'),globals())
