"""Mark CartoonStreet building mesh templates for the regional skyline shader."""
import unreal

assets = unreal.EditorAssetLibrary
system = unreal.get_engine_subsystem(unreal.SubobjectDataSubsystem)
library = unreal.SubobjectDataBlueprintFunctionLibrary
folder = "/Game/CartoonStreet/BP_Buiding"
for path in assets.list_assets(folder):
    if not path.split("/")[-1].startswith("BP_Building_"):
        continue
    blueprint = assets.load_asset(path)
    changed = False
    for handle in system.k2_gather_subobject_data_for_blueprint(blueprint):
        component = library.get_object_for_blueprint(library.get_data(handle), blueprint)
        if not isinstance(component, unreal.StaticMeshComponent) or not component.static_mesh:
            continue
        if component.get_outermost() != blueprint.get_outermost():
            continue
        if component.get_editor_property("custom_depth_stencil_value") not in (0, 237):
            continue
        if component.render_custom_depth and component.custom_depth_stencil_value == 237:
            continue
        component.modify()
        component.set_editor_property("custom_depth_stencil_value", 237)
        component.set_editor_property("render_custom_depth", True)
        changed = True
    if changed:
        unreal.BlueprintEditorLibrary.compile_blueprint(blueprint)
        assert assets.save_loaded_asset(blueprint, False), path
        unreal.log("Marked skyline building " + path)
