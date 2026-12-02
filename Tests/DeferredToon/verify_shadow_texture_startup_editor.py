"""Run with Level_Day as the startup map in a fresh D3D12 editor, without saving."""
import os
from pathlib import Path
import unreal


editor = unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem)
world = editor.get_editor_world()
actors = unreal.get_editor_subsystem(unreal.EditorActorSubsystem)
folder = Path(os.getenv("TOON_SHADOW_STARTUP_OUTPUT") or unreal.Paths.project_saved_dir()) / "ShadowStartup"
folder.mkdir(exist_ok=True, parents=True)
styles = {}
for actor in actors.get_all_level_actors():
    component = actor.get_component_by_class(unreal.DeferredToonVolumeComponent)
    if component:
        style = component.get_editor_property("shared_shading_profile") or component
        texture = style.get_editor_property("shadow_texture")
        if texture:
            styles[style] = texture
assert styles, "The startup map needs a configured shadow texture"
editor.set_level_viewport_camera_info(unreal.Vector(1035, -4481, 235), unreal.Rotator(pitch=0, yaw=-90, roll=0))
actors.select_nothing()
for setting in ("r.Toon.DeferredVolumes.DebugView 126", "r.AntiAliasingMethod 0", "r.ScreenPercentage 100",
                "r.EyeAdaptationQuality 0", "r.EyeAdaptation.PreExposureOverride 1"):
    unreal.SystemLibrary.execute_console_command(world, setting)


def set_textures(restore):
    for style, texture in styles.items():
        style.set_editor_property("shadow_texture", texture if restore else None)


def capture(name):
    global pending
    pending = unreal.AutomationLibrary.take_high_res_screenshot(
        800, 680, str((folder / (name + ".png")).resolve()), delay=.05)


def debug(view):
    unreal.SystemLibrary.execute_console_command(world, f"r.Toon.DeferredVolumes.DebugView {view}")


steps = []
for name in ("startup", "empty", "restored"):
    if name != "startup":
        steps.append((set_textures, name == "restored"))
    steps.extend([(debug, 0), (capture, name + "_scene"), (debug, 126), (capture, name)])
pending = None
frame = 0


def tick(delta):
    global frame
    if pending and not pending.is_task_done():
        return
    frame += 1
    if frame < 90 or (frame - 90) % 25:
        return
    index = (frame - 90) // 25
    if index < len(steps):
        action, arg = steps[index]
        action(arg)
        return
    unreal.unregister_slate_post_tick_callback(handle)
    unreal.EditorPythonScripting.set_keep_python_script_alive(False)


unreal.EditorPythonScripting.set_keep_python_script_alive(True)
handle = unreal.register_slate_post_tick_callback(tick)
