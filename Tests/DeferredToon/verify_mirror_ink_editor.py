"""Run via -ExecutePythonScript in a dedicated Level_Day_Kogecha editor process.
Uses only PIE actors. Check the printed folder with check_mirror_ink.py.
Add -mirrorinkrdg on a typed RGBA16F UAV target to verify in-place bindings.
"""
from pathlib import Path
import time
import traceback
import unreal as ue

editor = ue.get_editor_subsystem(ue.UnrealEditorSubsystem)
level = ue.get_editor_subsystem(ue.LevelEditorSubsystem)
assert editor.get_editor_world().get_name() == "Level_Day_Kogecha"
out = Path(ue.Paths.convert_relative_path_to_full(ue.Paths.project_saved_dir())) / "Automation" / time.strftime("ToonMirrorInk-%Y%m%d-%H%M%S")
out.mkdir(parents=True)
ue.log("MIRROR_INK_OUTPUT: " + str(out))


def capture():
    while True:
        worlds = ue.EditorLevelLibrary.get_pie_worlds(False)
        if worlds:
            world = worlds[0]
            player = ue.GameplayStatics.get_player_controller(world, 0)
            if player:
                break
        yield
    pawn = ue.GameplayStatics.get_player_pawn(world, 0)
    if pawn:
        pawn.set_actor_hidden_in_game(True)
    camera = next(a for a in ue.GameplayStatics.get_all_actors_of_class(world, ue.CameraActor)
                  if a.get_actor_label() == "CameraActor3")
    camera.camera_component.set_editor_property("constrain_aspect_ratio", False)
    camera.camera_component.set_editor_property("field_of_view", 84.0)
    player.set_view_target_with_blend(camera, 0)

    def aim(yaw):
        rot = ue.Rotator(pitch=9, yaw=yaw, roll=0)
        loc = ue.Vector(491, -4397, 285) - ue.MathLibrary.get_forward_vector(rot) * 125
        camera.set_actor_location_and_rotation(loc, rot, False, False)

    def cmd(s):
        ue.SystemLibrary.execute_console_command(world, s, player)

    def shot(name, delay=65):
        yield from range(delay)
        file = out / (name + ".png")
        cmd(f'Shot filename="{file.as_posix()}" -nosuffix')
        for _ in range(120):
            yield
            if file.exists():
                return
        raise RuntimeError("Missing screenshot " + name)

    aim(-29)
    for command in ("Toon.Test.ViewportSize 2564 1344", "ShowFlag.MotionBlur 0",
                    "r.Toon.DeferredVolumes.RegionForceTier -1", "r.Toon.SDF 31",
                    "r.Toon.SDF.Structure 4", "r.Toon.SDF.Retry 2", "r.Toon.SDF.HoleFill 1",
                    "r.Toon.DeferredVolumes.DebugView 120", "r.TSR.History.ScreenPercentage 100"):
        cmd(command)
    yield from range(280)
    for name, method, upsample, separate in (("tsr", 4, 1, 1), ("off", 0, 0, 1), ("early", 2, 1, 0),
                                              ("native", 2, 0, 1), ("taa", 2, 1, 1)):
        cmd(f"r.AntiAliasingMethod {method}")
        cmd(f"r.TemporalAA.Upsampling {upsample}")
        cmd("r.ScreenPercentage " + ("61.8" if upsample else "100"))
        cmd(f"r.Toon.Outline.TAAInk {separate}")
        player.player_camera_manager.set_game_camera_cut_this_frame()
        for mode, strength, suffix in ((0, .75, "off"), (1, .75, "mask")):
            cmd(f"r.Toon.SDF.Outline {mode}")
            cmd(f"r.Toon.SDF.OutlineStrength {strength}")
            yield from shot(name + "_" + suffix)
    # Check visible cloud strokes as well as the diagnostic mask, at the same pose.
    cmd("r.Toon.DeferredVolumes.DebugView 0")
    for ink, name in ((0, "cloud_fill"), (1, "cloud_ink")):
        cmd(f"r.Toon.SDF.Outline {ink}")
        yield from shot(name)
    cmd("r.Toon.DeferredVolumes.DebugView 120")
    yield from range(65)
    for i in range(1, 41):
        aim(-29 - .4 * i)
        yield
    yield from shot("stop", 0)
    yield from shot("rest")
    cmd("r.Toon.SDF.OutlineStrength 0")
    yield from shot("zero", 1)
    cmd("r.Toon.SDF.OutlineStrength 0.75")
    cmd("r.Toon.DeferredVolumes.DebugView 121")
    yield from shot("depth")
    if "-mirrorinkrdg" in ue.SystemLibrary.get_command_line().lower():
        # Record only local RDG descriptors after the time-sensitive motion checks.
        (out / "rdg").mkdir()
        for command in ("r.DumpGPU.Upload 0", "r.DumpGPU.Explore 0", "r.DumpGPU.Buffer 0",
                        "r.DumpGPU.Texture 1", "r.DumpGPU.PassParameters 0", "r.DumpGPU.Root *ToonSDF.MirrorInk*"):
            cmd(command)
        for debug in (0, 120):
            cmd(f"r.Toon.DeferredVolumes.DebugView {debug}")
            yield from range(30)
            directory = (out / "rdg" / str(debug)).as_posix()
            cmd(f'r.DumpGPU.Directory "{directory}"')
            cmd("DumpGPU")
            yield from range(40)
    cmd("r.Toon.DeferredVolumes.DebugView 0")
    cmd("r.Toon.SDF 0")
    cmd("Toon.Test.ViewportSize 0 0")
    ue.log("MIRROR_INK_CAPTURED")


def tick(dt):
    global busy
    if busy:
        return
    busy = True
    try:
        if time.monotonic() > deadline:
            raise RuntimeError("PIE timeout")
        next(frames)
        return
    except StopIteration:
        pass
    except Exception:
        ue.log_error(traceback.format_exc())
    finally:
        busy = False
    ue.unregister_slate_post_tick_callback(handle)
    level.editor_request_end_play()
    ue.EditorPythonScripting.set_keep_python_script_alive(False)


ue.EditorPythonScripting.set_keep_python_script_alive(True)
frames, busy, deadline = capture(), False, time.monotonic() + 900
level.editor_request_begin_play()
handle = ue.register_slate_post_tick_callback(tick)
