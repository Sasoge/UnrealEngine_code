"""Transient GPU/source-extraction checks; never saves scene or texture assets."""
from pathlib import Path
import json
import struct
import unreal

source = Path(__file__).with_name('verify_shadow_texture_variation_editor.py').read_text(encoding='utf-8-sig')
exec(compile(source.split('\nphases = [', 1)[0], 'palette_setup', 'exec'), globals())
out = Path(unreal.Paths.project_saved_dir()) / 'Automation/ShadowTextureSourceColors'
out.mkdir(parents=True, exist_ok=True)
colors = [(16, 32, 64), (48, 80, 128), (96, 144, 208)]

def make_texture(name, pixel):
    path = out / (name + '.tga')
    path.write_bytes(struct.pack('<BBBHHBHHHHBB', 0, 0, 2, 0, 0, 0, 0, 0, 96, 96, 32, 0x28)
                     + b''.join(bytes((c[2], c[1], c[0], c[3])) for y in range(96) for x in range(96) for c in [pixel(x, y)]))
    task = unreal.AssetImportTask()
    task.set_editor_property('filename', str(path.resolve()))
    task.set_editor_property('destination_path', '/Game/__DeferredToonTransientTests')
    task.set_editor_property('destination_name', name)
    task.set_editor_property('automated', True)
    task.set_editor_property('save', False)
    unreal.AssetToolsHelpers.get_asset_tools().import_asset_tasks([task])
    asset = task.get_objects()[0]
    asset.set_editor_property('srgb', False)
    asset.set_editor_property('compression_settings', unreal.TextureCompressionSettings.TC_VECTOR_DISPLACEMENTMAP)
    asset.set_editor_property('mip_gen_settings', unreal.TextureMipGenSettings.TMGS_NO_MIPMAPS)
    return asset

three = make_texture('ThreeColorFixture', lambda x, y: (*colors[(x // 8 + y // 12) % 3], 255))
transparent = make_texture('PaletteAlphaFixture', lambda x, y: (*colors[1], 255 if x < 48 else 0))
hidden_green = make_texture('PaletteHiddenGreen', lambda x, y: (0, 255, 0, 0) if x >= 72 else (*colors[x // 24], 255))

other_colors = [(20, 8, 5), (90, 36, 16), (200, 130, 60)]
other = make_texture('OtherThreeColorFixture', lambda x, y: (*other_colors[(x // 8 + y // 12) % 3], 255))

def stored(v):
    return [[getattr(c, k) for k in ['r', 'g', 'b']] for c in v.get_shadow_texture_source_colors()]

def enabled(value): apply('set_preserve_shadow_texture_colors', value)

def texture_property(value):
    for v in volumes:
        v.set_editor_property('shadow_texture', value)

def check_colors(expected):
    for v in volumes:
        actual = stored(v)
        assert len(actual) == 3
        assert max(abs(a-b) for c, e in zip(actual, expected) for a, b in zip(c, e)) < 1e-4, (actual, expected)

assert unreal.get_default_object(unreal.DeferredToonVolumeComponent).get_editor_property('preserve_shadow_texture_colors')
expected = [[channel / 255 for channel in c] for c in colors]
other_expected = [[channel / 255 for channel in c] for c in other_colors]
enabled(True)
texture(hidden_green)
check_colors(expected)
texture_property(three)
check_colors(expected)
three.set_editor_property('srgb', True)
srgb_expected = [[c / 12.92 if c <= .04045 else ((c + .055) / 1.055) ** 2.4 for c in row] for row in expected]
check_colors(srgb_expected)  # Texture-property notifications must refresh automatically.
three.set_editor_property('srgb', False)
check_colors(expected)
before = [stored(v) for v in volumes]
texture(three)
assert before == [stored(v) for v in volumes], 'Same texture must keep cached source colors'
enabled(False)
texture(other)
enabled(True)
check_colors(other_expected)
texture(None)
assert all(not stored(v) for v in volumes), 'No source must invalidate the cached colors'

metadata = {'fixture': expected, 'replacement': other_expected}
def reference_texture():
    texture_property(reference)
    metadata['reference'] = stored(volumes[0])
    assert len(metadata['reference']) == 3
    (out / 'colors.json').write_text(json.dumps(metadata), encoding='utf-8')

def slope(value):
    # A 45-degree plane mixes X and Z projections equally. Correct pre-projection
    # quantization yields the six pairwise averages of three source colors.
    plane.set_actor_rotation(unreal.Rotator(pitch=45 if value else 0, yaw=0, roll=0), False)

texture(three)
variation(1)
enabled(False)
phases = [
    ('coverage', [lambda: d(1)]),
    ('mixed', [lambda: d(0)]),
    ('preserved', [lambda: enabled(True)]),
    ('repeat', []),
    ('no-variation', [lambda: variation(0)]),
    ('slope-coverage', [lambda: variation(1), lambda: slope(True), lambda: d(1)]),
    ('slope', [lambda: d(0)]),
    ('slope-mixed', [lambda: enabled(False)]),
    ('restored', [lambda: slope(False), lambda: enabled(True)]),
    ('replacement', [lambda: texture_property(other)]),
    ('scope-mask', [lambda: texture(three), lambda: sun.set_visibility(True), lambda: blocker.set_is_temporarily_hidden_in_editor(False), lambda: d(22)]),
    ('scope-off', [lambda: d(0), lambda: enabled(False)]),
    ('scope-on', [lambda: enabled(True)]),
    ('scope-mask-after', [lambda: d(22)]),
    ('reference-on', [lambda: d(0), lambda: sun.set_visibility(False), lambda: blocker.set_is_temporarily_hidden_in_editor(True), reference_texture]),
    ('reference-off', [lambda: enabled(False)]),
    ('reference-restored', [lambda: enabled(True)]),
    ('alpha-off', [lambda: texture(transparent), lambda: enabled(False)]),
    ('alpha-on', [lambda: enabled(True)]),
    ('missing-off', [lambda: texture(None), lambda: enabled(False)]),
    ('missing-on', [lambda: enabled(True)]),
]
exec(compile('\nphase = 0\n' + loop.replace('INDIRECT_DIFFUSE', 'SHADOW_SOURCE_COLORS'), 'source_colors_loop', 'exec'), globals())
