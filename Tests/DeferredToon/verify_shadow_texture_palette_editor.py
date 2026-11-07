"""Transient GPU/source-extraction checks; never saves scene or texture assets."""
from pathlib import Path
import json
import struct
import unreal

source = Path(__file__).with_name('verify_shadow_texture_variation_editor.py').read_text(encoding='utf-8-sig')
exec(compile(source.split('\nphases = [', 1)[0], 'palette_setup', 'exec'), globals())
out = Path(unreal.Paths.project_saved_dir()) / 'Automation/ShadowTexturePalette'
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

def stored(v):
    return [[getattr(c, k) for k in ['r', 'g', 'b']] for c in
            [v.get_editor_property('shadow_texture_palette_' + name) for name in ['dark', 'middle', 'light']]]

def extract():
    for v in volumes:
        v.extract_shadow_texture_palette()

def enabled(value): apply('set_use_shadow_texture_palette', value)

def palette(values):
    for v in volumes:
        v.set_shadow_texture_palette(*[unreal.LinearColor(*c, 1) for c in values])

expected = [[channel / 255 for channel in c] for c in colors]
texture(hidden_green)
extract()
for v in volumes:
    assert max(abs(a-b) for c, e in zip(stored(v), expected) for a, b in zip(c, e)) < 1e-5, 'Extraction includes invisible RGB'
texture(three)
three.set_editor_property('srgb', True)
extract()
srgb_expected = [[c / 12.92 if c <= .04045 else ((c + .055) / 1.055) ** 2.4 for c in row] for row in expected]
for v in volumes:
    assert max(abs(a-b) for c, e in zip(stored(v), srgb_expected) for a, b in zip(c, e)) < 1e-4, 'Source gamma mismatch'
three.set_editor_property('srgb', False)
extract()
before = [stored(v) for v in volumes]
extract()
assert before == [stored(v) for v in volumes], 'Extraction must be deterministic'
texture(None)
extract()
assert before == [stored(v) for v in volumes], 'Missing source must preserve the palette'

metadata = {'fixture': expected, 'manual': [[.06, .01, .02], [.2, .06, .01], [.45, .24, .03]]}

def reference_palette():
    extract()
    metadata['reference'] = stored(volumes[0])
    (out / 'palettes.json').write_text(json.dumps(metadata), encoding='utf-8')

def slope(value): plane.set_actor_rotation(unreal.Rotator(pitch=30 if value else 0, yaw=0, roll=20 if value else 0), False)

texture(three)
variation(1)
enabled(False)
phases = [
    ('coverage', [lambda: d(1)]),
    ('mixed', [lambda: d(0)]),
    ('palette', [extract]),
    ('repeat', []),
    ('no-variation', [lambda: variation(0)]),
    ('slope-coverage', [lambda: variation(1), lambda: slope(True), lambda: d(1)]),
    ('slope', [lambda: d(0)]),
    ('slope-mixed', [lambda: enabled(False)]),
    ('restored', [lambda: slope(False), lambda: enabled(True)]),
    ('manual', [lambda: palette(metadata['manual'])]),
    ('scope-mask', [extract, lambda: sun.set_visibility(True), lambda: blocker.set_is_temporarily_hidden_in_editor(False), lambda: d(22)]),
    ('scope-off', [lambda: d(0), lambda: enabled(False)]),
    ('scope-on', [lambda: enabled(True)]),
    ('scope-mask-after', [lambda: d(22)]),
    ('reference-off', [lambda: d(0), lambda: sun.set_visibility(False), lambda: blocker.set_is_temporarily_hidden_in_editor(True), lambda: texture(reference), lambda: enabled(False)]),
    ('reference-on', [reference_palette]),
    ('reference-restored', [lambda: enabled(False)]),
    ('alpha-off', [lambda: texture(transparent), lambda: palette([expected[1]] * 3)]),
    ('alpha-on', [lambda: enabled(True)]),
]
exec(compile('\nphase = 0\n' + loop.replace('INDIRECT_DIFFUSE', 'SHADOW_PALETTE'), 'palette_loop', 'exec'), globals())
