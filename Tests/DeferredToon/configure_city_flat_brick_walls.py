"""Apply the flat brick facade palette to CartoonStreet using UE editor Python."""
import struct
from pathlib import Path

import unreal


materials = "/Game/CartoonStreet/Materials/"
textures = "/Game/CartoonStreet/Textures/"
assets = unreal.EditorAssetLibrary
editing = unreal.MaterialEditingLibrary
source = Path(unreal.Paths.convert_relative_path_to_full(unreal.Paths.project_dir())) / "SourceArt/FlatWalls"

# Median sRGB of the active wall albedos in Level_Day, excluding the narrow grout by area.
palette = {
    "MI_CeramicTile_01": (189, 174, 147),
    "MI_CeramicTile_02": (201, 147, 120),
    "MI_Wall_01": (171, 125, 106),
    "MI_Wall_02": (157, 151, 129),
    "MI_Wall_04": (162, 167, 162),
    "MI_Wall_05": (145, 146, 132),
    "MI_Wall_08": (156, 136, 123),
    "MI_FacadeTile_07": (181, 108, 82),
}


# Flat, linear MRH. Each original brick map has zero metal and full height.
# Wall_02 originally sampled sRGB, so convert its median green (156) to linear (85).
roughness = {
    "MI_CeramicTile_01": 24, "MI_CeramicTile_02": 21, "MI_Wall_01": 133,
    "MI_Wall_02": 85, "MI_Wall_04": 122, "MI_Wall_05": 152,
    "MI_Wall_07": 146, "MI_Wall_08": 131,
}


def solid_texture(name, rgb, mask=False):
    texture_name = "T_Flat_" + name.removeprefix("MI_")
    if mask:
        texture_name += "_MRH"
    folder = textures + "FlatWalls"
    path = folder + "/" + texture_name
    source.mkdir(parents=True, exist_ok=True)
    file = source / (texture_name + ".tga")
    # Uncompressed 4x4 BGR, suitable for one BC texture block.
    data = struct.pack("<BBBHHBHHHHBB", 0, 0, 2, 0, 0, 0, 0, 0, 4, 4, 24, 0) + bytes(reversed(rgb)) * 16
    if file.exists() and file.read_bytes() == data and assets.does_asset_exist(path):
        return assets.load_asset(path)
    file.write_bytes(data)
    task = unreal.AssetImportTask()
    task.filename = str(file)
    task.destination_path = folder
    task.automated = True
    task.replace_existing = True
    task.save = True
    unreal.AssetToolsHelpers.get_asset_tools().import_asset_tasks([task])
    texture = assets.load_asset(path)
    assert texture, path
    if mask:
        texture.set_editor_property("compression_settings", unreal.TextureCompressionSettings.TC_MASKS)
        texture.set_editor_property("srgb", False)
        assert assets.save_loaded_asset(texture, False)
    else:
        assert texture.get_editor_property("srgb"), path
    return texture


mesh = assets.load_asset("/Game/CartoonStreet/Meshes/Building/SM_Building_07")
slot = mesh.get_material_index("CeramicTile_01")
assert slot >= 0 and mesh.get_material(slot).get_name() in ("MI_FloorTile_02", "MI_FacadeTile_07")
facade = materials + "MI_FacadeTile_07"
if not assets.does_asset_exist(facade):
    assert assets.duplicate_asset(materials + "MI_FloorTile_02", facade)

colors = {name: solid_texture(name, rgb) for name, rgb in palette.items()}
# This facade already has a uniform albedo, but its normal and packed map still carry grooves.
colors["MI_Wall_07"] = assets.load_asset(textures + "Tile/T_Wall_09_BaseColor_Solid")
normal = assets.load_asset(textures + "T_Basic_Normal")
packed = assets.load_asset(textures + "T_Basic_RMH")
for name, color in colors.items():
    surface = solid_texture(name, (0, roughness[name], 255), mask=True) if name in roughness else packed
    instance = assets.load_asset(materials + name)
    for parameter, texture in (("Color", color), ("Normal", normal), ("MRH", surface)):
        assert instance and texture
        if editing.get_material_instance_texture_parameter_value(instance, parameter) != texture:
            editing.set_material_instance_texture_parameter_value(instance, parameter, texture)
            assert editing.get_material_instance_texture_parameter_value(instance, parameter) == texture, (name, parameter)
    for switch in ("BumpOffset", "Line"):
        if editing.get_material_instance_static_switch_parameter_value(instance, switch):
            editing.set_material_instance_static_switch_parameter_value(instance, switch, False)
            assert not editing.get_material_instance_static_switch_parameter_value(instance, switch)
    assert assets.save_loaded_asset(instance)

if mesh.get_material(slot) != assets.load_asset(facade):
    mesh.set_material(slot, assets.load_asset(facade))
    assert assets.save_loaded_asset(mesh, False)
unreal.log("FLAT_WALLS_APPLIED")
