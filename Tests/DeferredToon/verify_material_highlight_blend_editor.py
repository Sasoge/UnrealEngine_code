"""Render material endpoint interpolation; temporary edits only, no asset saves."""
from pathlib import Path
import unreal

source = Path(__file__).with_name('verify_material_specular_color_editor.py').read_text(encoding='utf-8-sig')
exec(compile(source.split('\nphases = [', 1)[0], 'highlight_blend_setup', 'exec'), globals())
out = Path(unreal.Paths.project_saved_dir()) / 'Automation/MaterialHighlightBlend'
out.mkdir(parents=True, exist_ok=True)
endpoint = make_material((.4, .16, .08))
# Make the fixture independent of the user's saved test-sphere scale.
next(a for a in actors if a.get_actor_label() == 'Sphere').set_actor_scale3d(unreal.Vector(2, 2, 2))


def palette(rgb):
    apply('set_base_color_weight', 0)
    apply('set_lit_color_replace_weight', 1)
    apply('set_shadow_color_replace_weight', 1)
    for volume in volumes:
        entries = list(volume.get_editor_property('light_bands'))
        for entry in entries:
            entry.set_editor_property('override_color', True)
            entry.set_editor_property('color', unreal.LinearColor(*rgb, 1))
            entry.set_editor_property('shadow_mapping_weight', 0)
        volume.set_light_bands(entries)


def highlight_bands():
    entries = []
    for minimum, level in [(.02, .3), (.1, .6), (.5, 1)]:
        entry = unreal.DeferredToonSpecularBand()
        entry.set_editor_property('min_highlight', minimum)
        entry.set_editor_property('output_level', level)
        entries.append(entry)
    apply('set_direct_specular_bands', entries)


assign(endpoint)
palette((.04, .08, .12))
highlight_bands()
style(Style.HARD_MULTI_BAND)
apply('set_other_lighting_weight', 0)
apply('set_override_indirect_specular', False)
apply('set_override_emissive', False)
sun.set_cast_shadows(False)

phases = [
    ('coverage', [lambda: d(1)]),
    ('material', [lambda: d(33)]),
    ('mask', [lambda: d(31)]),
    ('base', [lambda: intensity(0), lambda: d(0)]),
    ('blend', [lambda: intensity(1)]),
    ('box-color-ignored', [lambda: apply('set_direct_specular_color', unreal.LinearColor(0, 1, 0, 1))]),
    ('box-mode-ignored', [lambda: apply('set_direct_specular_color_mode', unreal.DeferredToonDirectSpecularColorMode.NATIVE_CHROMA)]),
    ('half-strength', [lambda: intensity(.5)]),
    ('strong-clamped', [lambda: intensity(3)]),
    ('target-contribution', [lambda: intensity(1), lambda: d(32)]),
    ('preexposure', [lambda: command('r.EyeAdaptation.PreExposureOverride 4'), lambda: d(0)]),
    ('black-target', [lambda: command('r.EyeAdaptation.PreExposureOverride 1'), lambda: assign(black)]),
    ('changed-base', [lambda: assign(endpoint), lambda: palette((.16, .04, .08)), lambda: intensity(0)]),
    ('changed-base-blend', [lambda: intensity(1)]),
    ('retained-base', [lambda: apply('set_other_lighting_weight', .1), lambda: intensity(0)]),
    ('retained-base-blend', [lambda: intensity(1)]),
    ('fallback-base', [lambda: apply('set_other_lighting_weight', 0), lambda: palette((.04, .08, .12)), lambda: assign(plain), lambda: intensity(0)]),
    ('fallback', [lambda: intensity(1), lambda: apply('set_direct_specular_color_mode', unreal.DeferredToonDirectSpecularColorMode.FIXED_COLOR), lambda: apply('set_direct_specular_color', unreal.LinearColor(.08, .04, .02, 1))]),
    ('fallback-contribution', [lambda: d(32)]),
    ('single-mask', [lambda: assign(endpoint), lambda: style(Style.HARD_SINGLE_BAND), lambda: threshold(.1), lambda: d(31)]),
    ('single-blend', [lambda: d(0)]),
    ('no-light', [lambda: sun.set_visibility(False), lambda: point.set_visibility(False)]),
    ('native-with-node', [lambda: sun.set_visibility(True), lambda: style(Style.NATIVE), lambda: apply('set_other_lighting_weight', 1)]),
    ('native-without-node', [lambda: assign(plain)]),
]
exec(compile('\nphase = 0\n' + loop, 'highlight_blend_loop', 'exec'), globals())
