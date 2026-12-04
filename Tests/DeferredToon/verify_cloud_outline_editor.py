"""Compare the saved cloud component tags in Level_Day, without saving test edits."""
from pathlib import Path
import os
import unreal


editor = unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem)
world = editor.get_editor_world()
actors = unreal.get_editor_subsystem(unreal.EditorActorSubsystem)
clouds = [c for actor in actors.get_all_level_actors()
          for c in actor.get_components_by_class(unreal.StaticMeshComponent)
          if unreal.Name("tooncloud") in c.component_tags]
assert clouds, "Tag the cloud mesh components in Level_Day before running the comparison"
folder = Path(os.getenv("CLOUD_OUTPUT") or unreal.Paths.project_saved_dir()) / "CloudOutline"
folder.mkdir(exist_ok=True, parents=True)
actors.select_nothing()
editor.set_level_viewport_camera_info(unreal.Vector(1035, -4481, 1500), unreal.Rotator(pitch=24, yaw=-65, roll=0))


def command(text):
    unreal.SystemLibrary.execute_console_command(world, text)


def remove_tags():
    for cloud in clouds:
        tags = [name for name in cloud.component_tags if name != unreal.Name("tooncloud")]
        cloud.set_editor_property("component_tags", tags)


def shot(name, scale=1):
    global pending
    pending = unreal.AutomationLibrary.take_high_res_screenshot(
        960 * scale, 540 * scale, str((folder / (name + ".png")).resolve()), delay=.04)


for value in ("r.AntiAliasingMethod 0", "r.ScreenPercentage 100", "r.EyeAdaptationQuality 0",
              "r.EyeAdaptation.PreExposureOverride 1", "r.Toon.Stroke.Preview 0"):
    command(value)
unreal.log("Toon cloud test targets: " + ", ".join(c.get_path_name() for c in clouds))
steps = [(shot, "startup"), (command, "r.Toon.CloudOutline.ColorEdgeOpacity 0"), (shot, "silhouette"),
         (command, "r.Toon.CloudOutline.ColorEdgeOpacity 1"), (shot, "full_color_edges"),
         (command, "r.Toon.CloudOutline.ColorEdgeOpacity 0.7"), (command, "r.Toon.CloudOutline.Width 2"), (shot, "wide"),
         (command, "r.Toon.CloudOutline.Width 0"), (shot, "off"),
         (command, "r.Toon.CloudOutline.Width 1"), (remove_tags,), (shot, "untagged")]
if "-cloudoutlineaa" in unreal.SystemLibrary.get_command_line().lower():
    # Matching display-space widths after 2x downsampling, same projection and exposure.
    steps = [(shot, "native"), (command, "r.Toon.CloudOutline.Width 0"), (shot, "native_off"),
             (shot, "reference_off", 2), (command, "r.Toon.CloudOutline.Width 2"), (shot, "reference", 2)]
pending = None
frame = 0


def tick(_):
    global frame
    if pending and not pending.is_task_done():
        return
    frame += 1
    if frame < 75 or (frame - 75) % 25:
        return
    index = (frame - 75) // 25
    if index < len(steps):
        action, *args = steps[index]
        action(*args)
        return
    unreal.unregister_slate_post_tick_callback(handle)
    unreal.EditorPythonScripting.set_keep_python_script_alive(False)


unreal.EditorPythonScripting.set_keep_python_script_alive(True)
handle = unreal.register_slate_post_tick_callback(tick)
