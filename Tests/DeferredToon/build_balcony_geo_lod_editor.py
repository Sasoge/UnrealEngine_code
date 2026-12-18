"""One-off asset builder for the test project. Use a fresh offscreen editor.
Pass -EnablePlugins=GeometryScripting and open Level_Day_Kogecha. Only creates
the GeoLOD assets and a new map. Existing demo paths are rejected.
"""

import unreal as u

world = u.get_editor_subsystem(u.UnrealEditorSubsystem).get_editor_world()
target = "/Game/CartoonStreet/Levels/Level_Day_BalconyLOD"
if world.get_name() != "Level_Day_Kogecha" or u.EditorAssetLibrary.does_asset_exist(target):
    raise RuntimeError("Run only in a fresh offscreen Level_Day_Kogecha with no existing demo map.")
ROOT = "/Game/CartoonStreet/Toon/GeoLOD"
SOURCE = "/Game/CartoonStreet/Meshes/Building/SM_Balcony_01"
OUT = ROOT + "/SM_Balcony_01_GeoLOD"
lib = u.EditorAssetLibrary
sm = u.get_editor_subsystem(u.StaticMeshEditorSubsystem)
edit = u.MaterialEditingLibrary
tools = u.AssetToolsHelpers.get_asset_tools()


def pigment(name, rgb):
    mat = tools.create_asset(name, ROOT, u.Material, u.MaterialFactoryNew())
    if not (mat):
        raise RuntimeError("Failed: mat")
    node = edit.create_material_expression
    color = node(mat, u.MaterialExpressionVectorParameter, -420, -60)
    color.set_editor_property("parameter_name", "Pigment")
    color.set_editor_property("default_value", u.LinearColor(*rgb, 1.0))
    if not (edit.connect_material_property(color, "", u.MaterialProperty.MP_BASE_COLOR)):
        raise RuntimeError(
            "Failed: edit.connect_material_property(color, '', u.MaterialProperty.MP_BASE_COLOR)"
        )
    for y, prop, value in [
        (150, u.MaterialProperty.MP_ROUGHNESS, 0.94),
        (300, u.MaterialProperty.MP_SPECULAR, 0.06),
    ]:
        c = node(mat, u.MaterialExpressionConstant, -240, y)
        c.set_editor_property("r", value)
        if not (edit.connect_material_property(c, "", prop)):
            raise RuntimeError("Failed: edit.connect_material_property(c, '', prop)")
    edit.recompile_material(mat)
    return mat


def balcony(lod):
    mesh = u.DynamicMesh()
    read = u.GeometryScriptMeshReadLOD()
    read.lod_type = u.GeometryScriptLODType.SOURCE_MODEL
    u.GeometryScript_AssetUtils.copy_mesh_from_static_mesh_v2(
        source, mesh, u.GeometryScriptCopyMeshFromAssetOptions(), read, False
    )
    if not (mesh.get_triangle_count() == 2028):
        raise RuntimeError("Failed: mesh.get_triangle_count() == 2028")
    _, count = mesh.delete_triangles_by_material_id(1)
    if not (count == 1692 and mesh.get_triangle_count() == 336):
        raise RuntimeError("Failed: count == 1692 and mesh.get_triangle_count() == 336")

    # Keep the original slab and its UVs. Build the U-shaped rail in local cm.
    def box(pos, dims, slot):
        part = u.DynamicMesh()
        part.append_box(u.GeometryScriptPrimitiveOptions(), u.Transform(location=u.Vector(*pos)), *dims)
        part.clear_material_i_ds(slot)
        mesh.append_mesh(part, u.Transform())

    def wrap(z, width, height, slot):
        box((0, 97.5, z), (470 + width, width, height), slot)
        for x in [-235, 235]:
            side = 97.5 - width * 0.5
            box((x, side * 0.5, z), (width, side, height), slot)

    if lod == 1:
        wrap(55, 7, 10, 1)
        wrap(166, 7, 12, 1)
        for x in [-235, 235]:
            box((x, 97.5, 65), (7, 7, 101), 1)
        # Four broad panes align with the windows on BP_Building_56.
        # Boxes share borders, never leaving a subpixel opening to the background.
        for x in [-95, 0, 95]:
            box((x, 97.5, 65), (12, 3, 101), 1)
        for a, b in [(-231.5, -101), (-89, -6), (6, 89), (101, 231.5)]:
            box(((a + b) * 0.5, 97.5, 65), (b - a, 3, 101), 2)
        for x in [-235, 235]:
            box((x, 47, 65), (3, 94, 101), 2)
    else:
        wrap(152, 9, 26, 1)
    u.log("PROXY mesh %d %d" % (lod, mesh.get_triangle_count()))
    return mesh


source = u.load_asset(SOURCE)
if not (source and sm.get_lod_count(source) == 1):
    raise RuntimeError("Failed: source and sm.get_lod_count(source) == 1")
if lib.does_asset_exist(OUT):
    raise RuntimeError(f"Already exists: {OUT}")
if any(lib.does_asset_exist(ROOT + "/" + n) for n in ["M_BalconyInk", "M_BalconyWash"]):
    raise RuntimeError(
        "Failed: all(not lib.does_asset_exist(ROOT+'/'+n) for n in ['M_BalconyInk', 'M_BalconyWash'])"
    )
proxies = [balcony(1), balcony(2)]
frame = pigment("M_BalconyInk", (0.365, 0.325, 0.32))
panel = pigment("M_BalconyWash", (0.63, 0.595, 0.55))
m = lib.duplicate_asset(SOURCE, OUT)
if not (m and m != source):
    raise RuntimeError("Failed: m and m != source")
settings = sm.get_nanite_settings(m)
settings.enabled = False
sm.set_nanite_settings(m, settings, True)
for i, mesh in enumerate(proxies, 1):
    lod = u.GeometryScriptMeshWriteLOD()
    lod.lod_index = i
    opt = u.GeometryScriptCopyMeshToAssetOptions()
    opt.enable_recompute_normals = False
    opt.enable_recompute_tangents = True
    opt.replace_materials = True
    opt.new_materials = [source.get_material(0), source.get_material(1), frame, panel]
    opt.new_material_slot_names = ["Wall_04", "Item_01", "Frame", "Fill"]
    _, status = u.GeometryScript_AssetUtils.copy_mesh_to_static_mesh(mesh, m, opt, lod, True)
    u.log("PROXY copy " + str(status))
    if not (status == u.GeometryScriptOutcomePins.SUCCESS):
        raise RuntimeError("Failed: status == u.GeometryScriptOutcomePins.SUCCESS")
for i, slots in enumerate([[0, 1], [0, 2, 3], [0, 2]]):
    if not (m.get_num_sections(i) == len(slots)):
        raise RuntimeError("Failed: m.get_num_sections(i) == len(slots)")
    for j, slot in enumerate(slots):
        if sm.get_lod_material_slot(m, i, j) != slot:
            sm.set_lod_material_slot(m, slot, i, j)
if not (sm.set_lod_screen_sizes(m, [1.0, 0.115, 0.037])):
    raise RuntimeError("Failed: sm.set_lod_screen_sizes(m,[1.0, .115, .037])")
for i in range(3):
    u.log(
        "PROXY saved %s %s %s"
        % (i, m.get_num_triangles(i), [sm.get_lod_material_slot(m, i, j) for j in range(m.get_num_sections(i))])
    )
u.log("PROXY screen " + str(sm.get_lod_screen_sizes(m)))
if sm.get_nanite_settings(m).enabled or not sm.get_nanite_settings(source).enabled:
    raise RuntimeError(
        "Failed: not sm.get_nanite_settings(m).enabled and sm.get_nanite_settings(source).enabled"
    )
for a in [frame, panel, m]:
    if not (lib.save_loaded_asset(a, only_if_is_dirty=False)):
        raise RuntimeError("Failed: lib.save_loaded_asset(a, only_if_is_dirty=False)")
sub = u.get_editor_subsystem(u.EditorActorSubsystem)
actor = next(a for a in sub.get_all_level_actors() if a.get_actor_label() == "BP_Building_56")
comp = next(c for c in actor.get_components_by_class(u.StaticMeshComponent) if c.get_name() == "SM_Balcony_04")
if not (comp.get_editor_property("static_mesh").get_name() == "SM_Balcony_01"):
    raise RuntimeError("Failed: comp.get_editor_property('static_mesh').get_name()=='SM_Balcony_01'")
mesh = m
sm = u.get_editor_subsystem(u.StaticMeshEditorSubsystem)
for i, slots in enumerate([[0, 1], [0, 2, 3], [0, 2]]):
    actual = [sm.get_lod_material_slot(mesh, i, j) for j in range(mesh.get_num_sections(i))]
    u.log("PROXY reloaded %s %s %s" % (i, mesh.get_num_triangles(i), actual))
    if not (actual == slots):
        raise RuntimeError("Failed: actual==slots")
u.log("PROXY " + str(sm.get_lod_screen_sizes(mesh)))
if sm.get_nanite_settings(mesh).enabled:
    raise RuntimeError("Failed: not sm.get_nanite_settings(mesh).enabled")
actor.modify()
comp.modify()
if not (comp.set_static_mesh(mesh)):
    raise RuntimeError("Failed: comp.set_static_mesh(mesh)")
if not (comp.get_material(0).get_name() == "MI_KG_Wall_04"):
    raise RuntimeError("Failed: comp.get_material(0).get_name()=='MI_KG_Wall_04'")
view = u.get_editor_subsystem(u.UnrealEditorSubsystem)


def pose(d):
    return u.Vector(2995.94, -8902.5 + d, 1435.4), u.Rotator(pitch=0, yaw=-90, roll=0)


for name, d, fov in [("01_Near", 970, 112.35), ("02_Far", 3350, 112.35), ("03_Silhouette", 4150, 154)]:
    loc, rot = pose(d)
    a = sub.spawn_actor_from_class(u.CameraActor, loc, rot)
    a.set_actor_label("BalconyLOD_" + name)
    a.set_folder_path("BalconyLOD")
    a.camera_component.set_editor_property("constrain_aspect_ratio", False)
    a.camera_component.set_editor_property("field_of_view", fov)
view.set_level_viewport_camera_info(*pose(1950))
sub.select_nothing()
if not (u.EditorLoadingAndSavingUtils.save_map(world, target)):
    raise RuntimeError("Failed: u.EditorLoadingAndSavingUtils.save_map(world,target)")
u.log("BALCONY_LOD_CREATED " + target)
