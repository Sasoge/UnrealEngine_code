"""Apply the blossom outline switch to the local CartoonStreet sample assets.

Run with the editor's -ExecutePythonScript option. The sample project is outside
engine source control. This saves M_Tree and its two blossom material instances.
"""
import unreal


library = unreal.MaterialEditingLibrary
folder = "/Game/CartoonStreet/Materials/"
parameter = "合并内部深度描边"
parent = unreal.load_asset(folder + "M_Tree")
instances = [unreal.load_asset(folder + name) for name in ("MI_Tree_01", "MI_Tree_02")]
if not parent or not all(instance and instance.get_base_material() == parent for instance in instances):
    raise RuntimeError("Expected both blossom instances to inherit M_Tree")

if parameter not in map(str, library.get_static_switch_parameter_names(parent)):
    output = library.create_material_expression(parent, unreal.MaterialExpressionToonOutlineClusterOutput, -1300, 1450)
    switch = library.create_material_expression(parent, unreal.MaterialExpressionStaticSwitchParameter, -1600, 1450)
    switch.set_editor_property("parameter_name", parameter)
    switch.set_editor_property("group", "Toon 描边")
    switch.set_editor_property("default_value", False)
    for value, pin, y in [(1.0, "True", 1450), (0.0, "False", 1570)]:
        constant = library.create_material_expression(parent, unreal.MaterialExpressionConstant, -1830, y)
        constant.set_editor_property("r", value)
        assert library.connect_material_expressions(constant, "", switch, pin)
    assert library.connect_material_expressions(switch, "", output, "Mask")
    library.recompile_material(parent)
    assert parameter in map(str, library.get_static_switch_parameter_names(parent))
    assert unreal.EditorAssetLibrary.save_loaded_asset(parent, False)

for instance in instances:
    if not library.get_material_instance_static_switch_parameter_value(instance, parameter):
        library.set_material_instance_static_switch_parameter_value(instance, parameter, True)
        assert library.get_material_instance_static_switch_parameter_value(instance, parameter)
        assert unreal.EditorAssetLibrary.save_loaded_asset(instance, False)
