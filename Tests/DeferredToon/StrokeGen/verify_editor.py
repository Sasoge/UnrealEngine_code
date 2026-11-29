"""Capture Level_Day in a separate D3D12 editor via -ExecutePythonScript."""

import os
from pathlib import Path

import unreal


editor = unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem)
actors = unreal.get_editor_subsystem(unreal.EditorActorSubsystem)
world = editor.get_editor_world()
folder = Path(os.getenv("STROKEGEN_OUTPUT") or unreal.Paths.project_saved_dir()) / "StrokeGen"
folder.mkdir(exist_ok=True, parents=True)


def command(text):
    unreal.SystemLibrary.execute_console_command(world, text)


def building():
    return next(a for a in actors.get_all_level_actors() if a.get_actor_label() == "BP_Building_71")


def camera_at(position, target):
    component = next(c for c in building().get_components_by_class(unreal.StaticMeshComponent) if c.get_name() == "SM_Eave_01")
    transform = component.get_world_transform()
    eye = transform.transform_location(position)
    look_at = transform.transform_location(target)
    editor.set_level_viewport_camera_info(eye, unreal.MathLibrary.find_look_at_rotation(eye, look_at))


def camera(offset, distance=445, height=-70, target_height=20):
    camera_at(unreal.Vector(offset, distance, height), unreal.Vector(0, 32, target_height))


def setup():
    actors.select_nothing()
    camera(-80)
    for setting in (
        "r.EyeAdaptationQuality 0", "r.AntiAliasingMethod 0", "r.ScreenPercentage 100",
        "r.Toon.DeferredVolumes.RegionForceTier 0", "r.Toon.Stroke.Preview 0", "r.Toon.Stroke.Width 3", "r.Toon.Stroke.Taper 8", "r.Toon.Stroke.Sources 1",
        "Toon.Stroke.Target BP_Building_71 SM_Eave_01",
    ):
        command(setting)


def shot(name):
    unreal.AutomationLibrary.take_high_res_screenshot(800, 480, str((folder / (name + ".png")).resolve()), delay=0.04)


steps = [
    (setup,), (shot, "scene"), (command, "r.Toon.Stroke.Preview 1"), (shot, "direction"),
    (command, "r.Toon.Stroke.Preview 2"), (shot, "arc"),
    (command, "r.Toon.Stroke.Preview 3"), (shot, "taper"), (command, "r.Toon.Stroke.Taper 0"), (shot, "uniform"),
    (camera, -45), (shot, "move"), (command, "r.Toon.Stroke.Preview 4"), (shot, "overlay"),
    (command, "r.Toon.Stroke.Taper 8"), (camera, -200, 740, 130, 130),
    (command, "r.Toon.Stroke.Preview 3"), (shot, "building_eave_only"),
    (command, "Toon.Stroke.Target BP_Building_71"), (shot, "building_ink"),
    (command, "r.Toon.Stroke.Width 2"), (shot, "width_2"),
    (command, "r.Toon.Stroke.Width 1.5"), (shot, "width_1_5"), (command, "r.Toon.Stroke.Width 3"),
    (command, "r.Toon.Stroke.Pen 0"), (shot, "round_ink"), (command, "r.Toon.Stroke.Pen 1"),
    (command, "r.Toon.Stroke.Preview 4"), (shot, "building_overlay"),
    (camera, -80), (command, "r.Toon.Stroke.Preview 3"), (shot, "building_close"),
    (camera, -40, 60, 0, 15), (shot, "building_near_plane"),
    (command, "r.Toon.Stroke.Preview 0"), (command, "Toon.Stroke.Target"),
]
def mask_target():
    command("r.CustomDepth 3")
    for part in building().get_components_by_class(unreal.StaticMeshComponent):
        if part.static_mesh and part.is_visible():
            part.set_render_custom_depth(True)
            part.set_custom_depth_stencil_value(255)


pending_task = None
if "-strokealignment" in unreal.SystemLibrary.get_command_line().lower():
    def edge_shot(name, mask=False):
        global pending_task
        pending_task = unreal.AutomationLibrary.take_high_res_screenshot(
            1000, 700, str((folder / (name + ".png")).resolve()), mask_enabled=mask, delay=0.04)


    # Sample the outer, nearly vertical edge below the roof overhang in Level_Day.
    steps = [(setup,), (mask_target,), (command, "Toon.Stroke.Target BP_Building_71"),
             (command, "r.Toon.Stroke.Width 1.5")]
    for label, eye, look in (
        ("close", (388.1631, 162.7864, 420), (443.1631, 2.7864, 505)),
        ("near", (423.1631, 56.7864, 485), (443.1631, 2.7864, 509)),
    ):
        steps += [(camera_at, unreal.Vector(*eye), unreal.Vector(*look)),
                  (command, "r.Toon.Stroke.Preview 3"), (edge_shot, label+"_ink"),
                  (command, "r.Toon.Stroke.Preview 4"), (edge_shot, label+"_overlay"),
                  (edge_shot, label+"_mask", True)]
    steps += [(command, "r.Toon.Stroke.Preview 0"), (command, "Toon.Stroke.Target")]

if "-strokelayers" in unreal.SystemLibrary.get_command_line().lower():
    def capture_layer(name, mask=False):
        global pending_task
        pending_task = unreal.AutomationLibrary.take_high_res_screenshot(
            800, 480, str((folder / (name + ".png")).resolve()), mask_enabled=mask, delay=0.04)


    def disable_highlight():
        for actor in actors.get_all_level_actors():
            for volume in actor.get_components_by_class(unreal.DeferredToonVolumeComponent):
                volume.set_direct_specular_intensity(0)


    steps = [(setup,), (camera, -200, 740, 130, 130), (mask_target,),
             (command, "Toon.Stroke.Target BP_Building_71"), (command, "r.Toon.Stroke.Width 1.5"),
             (command, "r.Toon.Stroke.Preview 3")]
    for bits, label in ((0, "off"), (1, "geometry"), (2, "diffuse"), (4, "highlight"), (7, "combined"),
                        (8, "material_ao"), (16, "indirect_ao"), (32, "indirect_diffuse"),
                        (64, "reflection"), (128, "shadow_texture"), (255, "all")):
        steps += [(command, f"r.Toon.Stroke.Sources {bits}"), (capture_layer, label)]
    steps += [(command, "r.Toon.Stroke.Sources 7"), (command, "r.Toon.Stroke.Preview 4"),
              (capture_layer, "overlay"), (capture_layer, "target", True),
              (disable_highlight,), (command, "r.Toon.Stroke.Sources 4"), (command, "r.Toon.Stroke.Preview 3"),
              (capture_layer, "highlight_off"),
              (command, "r.Toon.Stroke.Preview 0"), (command, "Toon.Stroke.Target")]

frame = 0


def tick(_delta):
    global frame
    if pending_task and not pending_task.is_task_done():
        return
    frame += 1
    if frame < 32 or (frame - 32) % 15:
        return
    index = (frame - 32) // 15
    if index == len(steps):
        unreal.unregister_slate_post_tick_callback(handle)
        unreal.EditorPythonScripting.set_keep_python_script_alive(False)
        return
    function, *args = steps[index]
    function(*args)


unreal.EditorPythonScripting.set_keep_python_script_alive(True)
handle = unreal.register_slate_post_tick_callback(tick)
