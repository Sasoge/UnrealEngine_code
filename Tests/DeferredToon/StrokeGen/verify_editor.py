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


def camera(offset):
    actor = next(a for a in actors.get_all_level_actors() if a.get_actor_label() == "BP_Building_71")
    component = next(c for c in actor.get_components_by_class(unreal.StaticMeshComponent) if c.get_name() == "SM_Eave_01")
    transform = component.get_world_transform()
    position = transform.transform_location(unreal.Vector(offset, 445, -70))
    target = transform.transform_location(unreal.Vector(0, 32, 20))
    editor.set_level_viewport_camera_info(position, unreal.MathLibrary.find_look_at_rotation(position, target))


def setup():
    actors.select_nothing()
    camera(-80)
    for setting in (
        "r.EyeAdaptationQuality 0", "r.AntiAliasingMethod 0", "r.ScreenPercentage 100",
        "r.Toon.DeferredVolumes.RegionForceTier 0", "r.Toon.Stroke.Preview 0", "r.Toon.Stroke.Taper 8",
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
    (command, "r.Toon.Stroke.Preview 0"), (command, "Toon.Stroke.Target"),
]
frame = 0


def tick(_delta):
    global frame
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
