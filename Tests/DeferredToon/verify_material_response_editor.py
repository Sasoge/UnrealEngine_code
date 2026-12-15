"""Run with -ExecutePythonScript on Level_Day_Kogecha in an independent editor. No saves."""
from pathlib import Path
import traceback
import unreal as u

out = Path(u.Paths.convert_relative_path_to_full(u.Paths.project_saved_dir())) / "Automation/ToonMaterialResponse"
out.mkdir(parents=True, exist_ok=True)
sub = u.get_editor_subsystem(u.EditorActorSubsystem)
level = u.get_editor_subsystem(u.LevelEditorSubsystem)
w = u.get_editor_subsystem(u.UnrealEditorSubsystem).get_editor_world()
assert w.get_name() == "Level_Day_Kogecha"
volumes = [c for a in sub.get_all_level_actors() for c in a.get_components_by_class(u.DeferredToonVolumeComponent)]
assets = []
mel = u.MaterialEditingLibrary


def execute(s):
    u.SystemLibrary.execute_console_command(w, s)


def material():
    m = u.new_object(u.Material)
    assets.append(m)
    def expr(cls):
        return mel.create_material_expression(m, cls)
    base = expr(u.MaterialExpressionConstant3Vector)
    base.set_editor_property("constant", u.LinearColor(.12, .28, .5, 1))
    assert mel.connect_material_property(base, "", u.MaterialProperty.MP_BASE_COLOR)
    for prop, value in [(u.MaterialProperty.MP_AMBIENT_OCCLUSION,.63), (u.MaterialProperty.MP_ROUGHNESS,1.)]:
        node = expr(u.MaterialExpressionConstant)
        node.set_editor_property("r", value)
        assert mel.connect_material_property(node, "", prop)
    for cls, name in [(u.MaterialExpressionToonMaterialClassOutput, "Group"), (u.MaterialExpressionToonOutlineClusterOutput, "Cluster")]:
        node = expr(cls)
        param = expr(u.MaterialExpressionScalarParameter)
        param.set_editor_property("parameter_name", name)
        assert mel.connect_material_expressions(param, "", node, "")
    mel.recompile_material(m)
    return m


def response(group, lit, dark, tint=0.):
    row = u.DeferredToonMaterialResponse()
    for k, v in dict(material_class=group, lit_base_color_weight=lit, shadow_base_color_weight=dark,
                     shadow_tint=u.LinearColor(.38, .012, .025, 1), shadow_tint_weight=tint).items():
        row.set_editor_property(k, v)
    return row


def capture(name, view=0, frames=15):
    global pending
    execute("r.Toon.DeferredVolumes.DebugView " + str(view))
    yield frames
    pending = u.AutomationLibrary.take_high_res_screenshot(1400, 600, str((out/(name+".png")).resolve()), camera=camera, delay=.1)
    yield 8


def run():
    global camera
    level.editor_set_game_view(True)
    for command in ["r.ScreenPercentage 100", "r.AntiAliasingMethod 0", "ShowFlag.SelectionOutline 0",
                    "ShowFlag.CompositeEditorPrimitives 0", "ShowFlag.BillboardSprites 0", "ShowFlag.Grid 0",
                    "ShowFlag.ModeWidgets 0", "r.Toon.DeferredVolumes 1", "r.Toon.Stroke.Preview 0"]:
        execute(command)
    camera = sub.spawn_actor_from_class(u.CameraActor, u.Vector(0,-8000,2400), u.Rotator(roll=0, pitch=0, yaw=-90), transient=True)
    cam = camera.get_component_by_class(u.CameraComponent)
    cam.set_editor_property("constrain_aspect_ratio", False)
    cam.set_editor_property("aspect_ratio", 1400/600)
    cam.set_editor_property("field_of_view", 90.)
    level.pilot_level_actor(camera)
    mat = material()
    for i in range(7):
        sphere = sub.spawn_actor_from_class(u.StaticMeshActor, u.Vector((i-3)*150,-8525,2400), transient=True)
        mesh = sphere.get_component_by_class(u.StaticMeshComponent)
        mesh.set_static_mesh(u.load_asset("/Engine/BasicShapes/Sphere"))
        sphere.set_actor_scale3d(u.Vector(1.04,1.04,1.04))
        inst = mesh.create_dynamic_material_instance(0, mat)
        assets.append(inst)
        inst.set_scalar_parameter_value("Group", float(i))
        inst.set_scalar_parameter_value("Cluster", float(i%2))
    sub.select_nothing()
    for v in volumes:
        v.make_shading_local()
        v.set_debug_view(u.DeferredToonDebugView.CONSOLE_GLOBAL)
        v.set_base_color_weight(.8)
        v.set_base_color_weights(False, 0, 0)
        v.set_material_responses([], False)
        v.set_other_lighting_weight(0)
        v.set_direct_specular_intensity(0)
        v.set_indirect_diffuse_intensity(0)
        v.set_indirect_specular_intensity(0)
        v.set_material_occlusion_strength(0)
        v.set_indirect_occlusion_strength(0)
        v.set_editor_property("enable_outline", False)
    yield from capture("classes", 17, 100)
    execute("r.EyeAdaptation.PreExposureOverride 1")
    yield from capture("ao", 14)
    yield from capture("bands", 22)
    execute("r.EyeAdaptation.PreExposureOverride 0")
    yield from capture("original")
    for v in volumes:
        v.set_base_color_weights(True, .8, .8)
    yield from capture("equal")
    for v in volumes:
        v.set_base_color_weights(True, .8, 0.)
    yield from capture("shadow")
    for v in volumes:
        v.set_base_color_weights(True, 0., .8)
    yield from capture("lit")
    classes = u.DeferredToonMaterialClass
    rules = [response(classes.ROAD, 0, 1), response(classes.METAL, 1, 0),
             response(classes.SKIN, .8, .8, 1), response(classes.CUSTOM, 0, 0)]
    for v in volumes:
        v.set_base_color_weights(False, 0, 0)
        v.set_material_responses(rules, False)
    yield from capture("weights", 18)
    yield from capture("batch")
    execute("r.Toon.DeferredVolumes.BatchVolumes 0")
    yield from capture("single")
    execute("r.Toon.DeferredVolumes.BatchVolumes 1")
    for v in volumes:
        v.set_editor_property("fixed_distance_tier",u.DeferredToonDistanceTier.FAR)
        v.set_editor_property("distance_tier_mode",u.DeferredToonDistanceMode.FIXED)
    yield from capture("far")
    for v in volumes:
        v.set_material_responses([], False)
    yield from capture("far_original")
    u.log("TOON_RESPONSE_COMPLETE")


pending = None
queue = run()
wait = 0


def tick(dt):
    global wait
    if queue.gi_running or (pending and not pending.is_task_done()):
        return
    if wait > 0:
        wait -= 1
        return
    try:
        wait = next(queue) - 1
        return
    except StopIteration:
        pass
    except Exception:
        u.log_error(traceback.format_exc())
    u.unregister_slate_post_tick_callback(handle)
    u.EditorPythonScripting.set_keep_python_script_alive(False)


u.EditorPythonScripting.set_keep_python_script_alive(True)
handle = u.register_slate_post_tick_callback(tick)
