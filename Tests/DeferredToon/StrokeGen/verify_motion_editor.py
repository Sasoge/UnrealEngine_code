"""Capture eight ordinary PIE frames per view in Level_Day. Run in a separate editor."""
import os
import struct
import time
from pathlib import Path

import unreal


actors = unreal.get_editor_subsystem(unreal.EditorActorSubsystem)
level = unreal.get_editor_subsystem(unreal.LevelEditorSubsystem)
actor = next(a for a in actors.get_all_level_actors() if a.get_actor_label() == "BP_Building_71")
part = next(c for c in actor.get_components_by_class(unreal.StaticMeshComponent) if c.get_name() == "SM_Eave_01")
xf = part.get_world_transform()
target = xf.transform_location(unreal.Vector(0, 32, 130))
folder = Path(os.getenv("STROKEGEN_OUTPUT") or unreal.Paths.project_saved_dir()).resolve() / "StrokeGen"
folder.mkdir(parents=True, exist_ok=True)
sources = 7 if "-strokelayers" in unreal.SystemLibrary.get_command_line().lower() else 1
cam = actors.spawn_actor_from_class(unreal.CameraActor, target)
cam.set_actor_label("StrokeMotionCamera")
cam.camera_component.set_editor_property("constrain_aspect_ratio", False)
level.editor_set_viewport_realtime(False)
level.editor_request_begin_play()
unreal.EditorPythonScripting.set_keep_python_script_alive(True)
pc = None
sample = frame = 0
pending = None
started = time.monotonic()


def pose(index):
    position = xf.transform_location(unreal.Vector(-200 + 0.7 * index, 740, 130))
    cam.set_actor_location_and_rotation(position, unreal.MathLibrary.find_look_at_rotation(position, target), False, True)


def tick(_delta):
    global pc, cam, sample, frame, pending
    try:
        if time.monotonic() - started > 180:
            raise RuntimeError(f"Timed out at sample {sample}, pending {pending}")
        if pc is None:
            worlds = unreal.EditorLevelLibrary.get_pie_worlds(False)
            if not worlds:
                return
            world = worlds[0]
            pc = unreal.GameplayStatics.get_player_controller(world, 0)
            if not pc:
                return
            cam = next(c for c in unreal.GameplayStatics.get_all_actors_of_class(world, unreal.CameraActor)
                       if c.get_actor_label() == "StrokeMotionCamera")
            pose(0)
            pc.set_view_target_with_blend(cam, 0)
            for setting in ("Toon.Test.ViewportSize 800 480", "r.AntiAliasingMethod 4", "r.ScreenPercentage 100",
                            "r.EyeAdaptationQuality 0", "r.EyeAdaptation.PreExposureOverride 1", "ShowFlag.MotionBlur 0",
                            "Toon.Stroke.Target BP_Building_71", f"r.Toon.Stroke.Sources {sources}", "r.Toon.Stroke.Width 3", "r.Toon.Stroke.Preview 3", "t.IdleWhenNotForeground 0"):
                unreal.SystemLibrary.execute_console_command(world, setting, pc)
        frame += 1
        if frame < 120:
            return
        if pending:
            if not pending.exists():
                return
            if struct.unpack(">II", pending.read_bytes()[16:24]) == (800, 480):
                sample += 1
            else:
                pending.rename(pending.with_name(f"discard-{time.time_ns()}.png"))
            pending = None
        if sample < 16:
            if sample >= 8:
                pose(sample - 8)
            group = "static" if sample < 8 else "pan"
            pending = folder / f"{group}_{sample % 8}.png"
            unreal.SystemLibrary.execute_console_command(pc, f'Shot filename="{pending}" -nosuffix', pc)
            return
    except Exception as error:
        unreal.log_error(str(error))
    level.editor_request_end_play()
    level.editor_set_viewport_realtime(True)
    unreal.unregister_slate_post_tick_callback(handle)
    unreal.EditorPythonScripting.set_keep_python_script_alive(False)


handle = unreal.register_slate_post_tick_callback(tick)
