"""Layer-outline GPU regression on a transient map; never save test assets.

Run with -d3d12 -sm6 or -d3d11 -sm5. HighResShot tests source gating;
verify_outline_temporal_editor.py separately tests ordinary frame history.
"""
from pathlib import Path
import struct
import unreal
base = Path(__file__).with_name('verify_outline_editor.py').read_text(encoding='utf-8-sig')
exec(compile(base.split('\nphases = [', 1)[0], 'outline_layer_setup', 'exec'), globals())
out = Path(unreal.Paths.project_saved_dir()) / ('Automation/ToonOutlineLayers-' + platform)
out.mkdir(parents=True, exist_ok=True)
v.set_stabilize_outlines(False)
outline(True, silhouette=False, bands=False)
v.set_additional_outline_sources(63)

# Exact stripe fixture supplies material AO and a colored decorative texture.
path = out / 'stripes.tga'
header = struct.pack('<BBBHHBHHHHBB', 0, 0, 2, 0, 0, 0, 0, 0, 64, 64, 32, 0x28)
path.write_bytes(header + b''.join(bytes((80, 40, 25, 255) if (x//16)%2 == 0 else (220, 180, 230, 255)) for y in range(64) for x in range(64)))
task = unreal.AssetImportTask()
for name, value in [('filename', str(path.resolve())), ('destination_path', '/Game/__DeferredToonTransientTests'),
                    ('destination_name', 'OutlineStripes'), ('automated', True), ('save', False)]:
    task.set_editor_property(name, value)
unreal.AssetToolsHelpers.get_asset_tools().import_asset_tasks([task])
stripe = task.get_objects()[0]
stripe.set_editor_property('srgb', False)
stripe.set_editor_property('mip_gen_settings', unreal.TextureMipGenSettings.TMGS_NO_MIPMAPS)
stripe.set_editor_property('compression_settings', unreal.TextureCompressionSettings.TC_VECTOR_DISPLACEMENTMAP)

glossy = unreal.new_object(unreal.Material)
for prop, value in [(unreal.MaterialProperty.MP_BASE_COLOR, .4), (unreal.MaterialProperty.MP_ROUGHNESS, .25), (unreal.MaterialProperty.MP_SPECULAR, .5)]:
    n = unreal.MaterialEditingLibrary.create_material_expression(glossy, unreal.MaterialExpressionConstant)
    n.set_editor_property('r', value)
    unreal.MaterialEditingLibrary.connect_material_property(n, '', prop)
n = unreal.MaterialEditingLibrary.create_material_expression(glossy, unreal.MaterialExpressionTextureSample)
n.set_editor_property('texture', stripe)
unreal.MaterialEditingLibrary.connect_material_property(n, 'R', unreal.MaterialProperty.MP_AMBIENT_OCCLUSION)
unreal.MaterialEditingLibrary.recompile_material(glossy)
for a in [sphere, cube, floor]: a.static_mesh_component.set_material(0, glossy)

sky = actors.spawn_actor_from_class(unreal.SkyLight, unreal.Vector(0,0,500)).light_component
sky.set_mobility(unreal.ComponentMobility.MOVABLE)
sky.set_editor_property('source_type', unreal.SkyLightSourceType.SLS_SPECIFIED_CUBEMAP)
sky.set_cubemap(unreal.load_asset('/Engine/MapTemplates/Sky/DaylightAmbientCubemap'))
sky.set_intensity(1)
sky.recapture_sky()
v.set_direct_specular_style(unreal.DeferredToonDirectSpecularStyle.HARD_MULTI_BAND)
def specbands(equal=False):
    bands=[]
    for t,l in [(.002,.3),(.01,.6),(.08,1)]:
        b=unreal.DeferredToonSpecularBand()
        b.set_editor_property('min_highlight',t)
        b.set_editor_property('output_level',1 if equal else l)
        bands.append(b)
    v.set_direct_specular_bands(bands)
specbands()
v.set_material_occlusion_mode(unreal.DeferredToonMaterialOcclusionMode.HARD_TWO_TONE)
v.set_material_occlusion_strength(0)
v.set_shadow_texture(stripe)
v.set_shadow_texture_tiling(unreal.Vector2D(24,24))
v.set_shadow_texture_variation(0)
def texture_weight(w):
    bands=list(v.get_editor_property('light_bands'))
    for b in bands: b.set_editor_property('shadow_mapping_weight',w)
    v.set_light_bands(bands)
    v.set_shadow_texture_weight(w)
v.set_override_indirect_diffuse(True)
v.set_indirect_diffuse_style(unreal.DeferredToonIndirectDiffuseStyle.TWO_TONE)
v.set_indirect_diffuse_threshold(.03)
v.set_indirect_diffuse_color(unreal.LinearColor(.4,.2,.1,1))
v.set_indirect_diffuse_dark_color(unreal.LinearColor(.02,.03,.05,1))
v.set_indirect_diffuse_intensity(1)
v.set_override_indirect_specular(True)
v.set_only_tagged_reflections(False)
v.set_indirect_specular_intensity(1)
v.set_reflection_style(unreal.DeferredToonReflectionStyle.HARD_BANDS)
v.set_reflection_band_count(5)
v.set_reflection_band_range(.2)
v.set_indirect_occlusion_mode(unreal.DeferredToonIndirectOcclusionMode.HARD_TWO_TONE)
v.set_indirect_occlusion_strength(1)
v.set_indirect_occlusion_threshold(.98)

phases=[
 ('highlight', [lambda:debug(125)]),
 ('highlight-zero', [lambda:v.set_direct_specular_intensity(0)]),
 ('highlight-native', [lambda:v.set_direct_specular_intensity(1),lambda:v.set_direct_specular_style(unreal.DeferredToonDirectSpecularStyle.NATIVE)]),
 ('texture', [lambda:debug(126),lambda:texture_weight(1)]),
 ('texture-zero', [lambda:texture_weight(0)]),
 ('material', [lambda:debug(127),lambda:v.set_material_occlusion_strength(1)]),
 ('material-native-highlight', [lambda:v.set_direct_specular_style(unreal.DeferredToonDirectSpecularStyle.NATIVE)]),
 ('material-zero', [lambda:v.set_direct_specular_style(unreal.DeferredToonDirectSpecularStyle.HARD_MULTI_BAND),lambda:v.set_material_occlusion_strength(0)]),
 ('ao', [lambda:debug(128)]),
 ('ao-zero', [lambda:v.set_indirect_occlusion_strength(0)]),
 ('indirect', [lambda:debug(129)]),
 ('indirect-zero', [lambda:v.set_indirect_diffuse_intensity(0)]),
 ('indirect-equal', [lambda:v.set_indirect_diffuse_intensity(1),lambda:v.set_indirect_diffuse_dark_color(unreal.LinearColor(.4,.2,.1,1))]),
 ('reflection', [lambda:debug(130)]),
 ('reflection-zero', [lambda:v.set_indirect_specular_intensity(0)]),
 ('reflection-native', [lambda:v.set_indirect_specular_intensity(1),lambda:v.set_reflection_style(unreal.DeferredToonReflectionStyle.NATIVE)]),
 ('combined', [lambda:debug(120),lambda:texture_weight(1),lambda:v.set_material_occlusion_strength(1),lambda:v.set_direct_specular_style(unreal.DeferredToonDirectSpecularStyle.HARD_MULTI_BAND)]),
 ('sources-off', [lambda:v.set_additional_outline_sources(0)]),
 ('normal-off', [lambda:debug(0)]),
 ('normal-on', [lambda:v.set_additional_outline_sources(63)]),
 ('opacity-zero', [lambda:outline(True,opacity=0,silhouette=False,bands=False)]),
 ('disabled', [lambda:outline(False,silhouette=False,bands=False)]),
]
exec(compile('\nphase = frame = 0'+base.split('\nphase = frame = 0',1)[1], 'outline_layer_loop','exec'),globals())
