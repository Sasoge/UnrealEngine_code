"""Actual GPU brighter-sample comparisons; all actor/asset edits are unsaved."""
from pathlib import Path
import struct
import unreal

source = Path(__file__).with_name('verify_direct_specular_editor.py').read_text(encoding='utf-8-sig')
exec(compile(source.split('\nphases = [', 1)[0], 'shadow_variation_setup', 'exec'), globals())
out = Path(unreal.Paths.project_saved_dir()) / 'Automation/ShadowTextureVariation'
out.mkdir(parents=True, exist_ok=True)
for actor in actors:
    if actor.get_components_by_class(unreal.StaticMeshComponent):
        actor.set_is_temporarily_hidden_in_editor(True)
actor_system = unreal.get_editor_subsystem(unreal.EditorActorSubsystem)
plane = actor_system.spawn_actor_from_class(unreal.StaticMeshActor, target)
plane.static_mesh_component.set_static_mesh(unreal.load_asset('/Engine/BasicShapes/Plane'))
plane.static_mesh_component.set_material(0, materials[0])
plane.set_actor_rotation(unreal.Rotator(pitch=0, yaw=0, roll=0), False)
plane.set_actor_scale3d(unreal.Vector(60, 60, 1))
blocker = actor_system.spawn_actor_from_class(unreal.StaticMeshActor, target + unreal.Vector(0, 0, 150))
blocker.static_mesh_component.set_static_mesh(unreal.load_asset('/Engine/BasicShapes/Cube'))
blocker.static_mesh_component.set_material(0, materials[0])
blocker.set_actor_scale3d(unreal.Vector(3, 3, 3))
blocker.set_is_temporarily_hidden_in_editor(True)
for mesh in [plane.static_mesh_component, blocker.static_mesh_component]:
    mesh.set_shadow_channel_mask(True, False, False)
    mesh.set_editor_property('lighting_channels', unreal.LightingChannels(True, False, False))
sun.set_cast_shadows(True)
camera = target + unreal.Vector(0, 0, 1300)
editor.set_level_viewport_camera_info(camera, unreal.Rotator(pitch=-90, yaw=0, roll=0))
for v in volumes:
    v.set_world_rotation(unreal.Rotator(pitch=0, yaw=0, roll=0), False, False)
    v.set_box_extent(unreal.Vector(2000, 2000, 2000))
    v.set_shadow_texture_tiling(unreal.Vector2D(16, 16))
    v.set_shadow_texture_offset(unreal.Vector2D(0, 0))
    v.set_shadow_texture_secondary_scale(1.37)
    v.set_shadow_texture_secondary_rotation(37)
    bands = []
    for minimum, value in [(0, 0), (.1, 1)]:
        band = unreal.DeferredToonLightBand()
        band.set_editor_property('min_response', minimum)
        band.set_editor_property('value', value)
        band.set_editor_property('override_color', True)
        band.set_editor_property('color', unreal.LinearColor(0, 0, 0, 1) if value == 0 else unreal.LinearColor(.2, .3, .4, 1))
        band.set_editor_property('shadow_mapping_weight', 1 if value == 0 else 0)
        bands.append(band)
    v.set_light_bands(bands)
    v.set_use_light_bands(True)
    v.set_output_mode(unreal.DeferredToonVolumeOutputMode.TOON_RECOMPOSE)
    v.set_lit_color_replace_weight(1)
    v.set_shadow_color_replace_weight(1)
    v.set_other_lighting_weight(0)
    v.set_override_emissive(False)
    v.set_override_indirect_specular(False)
    v.set_direct_specular_style(unreal.DeferredToonDirectSpecularStyle.NATIVE)
sun.set_visibility(False)
point.set_visibility(False)
sun_actor.set_actor_rotation(unreal.Rotator(pitch=-45, yaw=0, roll=0), False)
command('r.Shadow.Virtual.SMRT.RayCountDirectional 0')
checker = unreal.load_asset('/Engine/EngineResources/DefaultTexture')
white = unreal.load_asset('/Engine/EngineResources/WhiteSquareTexture')
reference = unreal.load_asset('/Game/CartoonStreet/exec-80bd385e-8642-47b9-aa7b-acd56ea76a3d') or checker

# Deliberately put green RGB under alpha=0 to detect cross-layer color leakage.
alpha_path = out / 'alpha-fixture.tga'
header = struct.pack('<BBBHHBHHHHBB', 0, 0, 2, 0, 0, 0, 0, 0, 64, 64, 32, 0x28)
alpha_path.write_bytes(header + b''.join(bytes((0, 0, 255, 255) if x < 32 else (0, 255, 0, 0)) for y in range(64) for x in range(64)))
task = unreal.AssetImportTask()
task.set_editor_property('filename', str(alpha_path.resolve()))
task.set_editor_property('destination_path', '/Game/__DeferredToonTransientTests')
task.set_editor_property('destination_name', 'ShadowVariationAlpha')
task.set_editor_property('automated', True)
task.set_editor_property('save', False)
unreal.AssetToolsHelpers.get_asset_tools().import_asset_tasks([task])
alpha_texture = task.get_objects()[0]
alpha_texture.set_editor_property('srgb', False)
alpha_texture.set_editor_property('compression_settings', unreal.TextureCompressionSettings.TC_VECTOR_DISPLACEMENTMAP)
alpha_texture.set_editor_property('mip_gen_settings', unreal.TextureMipGenSettings.TMGS_NO_MIPMAPS)

# Independent captures of A and a baked UV-shifted B verify whole-color selection,
# including filtered edges. Unequal RGB channels catch per-channel max mistakes.
selection_colors = [(204, 0, 13), (0, 102, 51), (13, 13, 179)]
def selection_pixel(x, y):
    return selection_colors[(x // 20 + y // 25) % 3]

def selection_texture(name, shifted, transparent=False):
    path = out / (name + '.tga')
    header = struct.pack('<BBBHHBHHHHBB', 0, 0, 2, 0, 0, 0, 0, 0, 100, 100, 32, 0x28)
    def source_pixel(x, y):
        if transparent:
            return (255, 0, 0, 255) if x < 50 else (0, 255, 0, 0)
        return (*selection_pixel(x, y), 255)
    pixels = [source_pixel((x + 37) % 100, (y + 61) % 100) if shifted else source_pixel(x, y)
              for y in range(100) for x in range(100)]
    path.write_bytes(header + b''.join(bytes((c[2], c[1], c[0], c[3])) for c in pixels))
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

selection_a = selection_texture('ShadowSelectionA', False)
selection_b = selection_texture('ShadowSelectionB', True)
alpha_a = selection_texture('ShadowAlphaSelectionA', False, True)
alpha_b = selection_texture('ShadowAlphaSelectionB', True, True)

def variation(value): apply('set_shadow_texture_variation', value)
def texture(value): apply('set_shadow_texture', value)
def set_camera(location): editor.set_level_viewport_camera_info(location, unreal.Rotator(pitch=-90, yaw=0, roll=0))

unreal.log('VARIATION_FIXTURE_CAMERA: ' + str(editor.get_level_viewport_camera_info()))
unreal.log('VARIATION_FIXTURE_PLANE: ' + str(plane.get_actor_transform()))
for v in volumes:
    unreal.log('VARIATION_FIXTURE_VOLUME: ' + str(v.get_world_transform()))

phases = [
    ('coverage', [lambda: d(1)]),
    ('periodic', [lambda: d(0), lambda: texture(checker), lambda: variation(0)]),
    ('varied', [lambda: variation(1)]),
    ('varied-repeat', []),
    ('varied-half', [lambda: variation(.5)]),
    ('scale-change', [lambda: variation(1), lambda: apply('set_shadow_texture_secondary_scale', 2.13)]),
    ('rotation-change', [lambda: apply('set_shadow_texture_secondary_scale', 1.37), lambda: apply('set_shadow_texture_secondary_rotation', -63)]),
    ('varied-camera', [lambda: apply('set_shadow_texture_secondary_rotation', 37), lambda: set_camera(camera + unreal.Vector(70, 0, 0))]),
    ('varied-restored', [lambda: set_camera(camera)]),
    ('periodic-restored', [lambda: variation(0)]),
    ('constant-off', [lambda: texture(white)]),
    ('constant-on', [lambda: variation(1)]),
    ('alpha-off', [lambda: texture(alpha_texture), lambda: variation(0)]),
    ('alpha', [lambda: variation(1)]),
    ('missing-off', [lambda: texture(None), lambda: variation(0)]),
    ('missing-on', [lambda: variation(1)]),
    ('scope-mask', [lambda: texture(checker), lambda: sun.set_visibility(True), lambda: blocker.set_is_temporarily_hidden_in_editor(False), lambda: d(22)]),
    ('scope-off', [lambda: d(0), lambda: variation(0)]),
    ('scope-on', [lambda: variation(1)]),
    ('grade-on', [lambda: apply('set_output_mode', unreal.DeferredToonVolumeOutputMode.DIRECT_LIGHT_GRADE)]),
    ('scope-mask-after', [lambda: d(22)]),
    ('reference-off', [lambda: sun.set_visibility(False), lambda: blocker.set_is_temporarily_hidden_in_editor(True), lambda: texture(reference), lambda: d(0), lambda: variation(0)]),
    ('reference-on', [lambda: variation(1)]),
    ('selection-a', [lambda: texture(selection_a), lambda: variation(0), lambda: apply('set_shadow_texture_secondary_scale', 1), lambda: apply('set_shadow_texture_secondary_rotation', 0)]),
    ('selection-b', [lambda: texture(selection_b)]),
    ('selection-brighter', [lambda: texture(selection_a), lambda: variation(1)]),
    ('selection-half', [lambda: variation(.5)]),
    ('selection-a-restored', [lambda: variation(0)]),
    ('alpha-selection-a', [lambda: texture(alpha_a)]),
    ('alpha-selection-b', [lambda: texture(alpha_b)]),
    ('alpha-selection-brighter', [lambda: texture(alpha_a), lambda: variation(1)]),
]
# Public band-value view is 22; all captures use the current public debug index table.
exec(compile('\nphase = 0\n' + loop.replace('INDIRECT_DIFFUSE', 'SHADOW_VARIATION'), 'shadow_variation_loop', 'exec'), globals())
