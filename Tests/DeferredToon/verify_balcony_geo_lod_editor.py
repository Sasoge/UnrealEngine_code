"""Run as -ExecutePythonScript on the demo map or the original in a fresh offscreen editor.
Only switches mesh/LOD in PIE. Pass the logged LOD_OUTPUT to check_balcony_geo_lod.py.
"""

from pathlib import Path
import struct
import time
import traceback
import unreal as u

name = u.get_editor_subsystem(u.UnrealEditorSubsystem).get_editor_world().get_name()
if not (name in ["Level_Day_BalconyLOD", "Level_Day_Kogecha"]):
    raise RuntimeError("Failed: name in ['Level_Day_BalconyLOD','Level_Day_Kogecha']")
original = name == "Level_Day_Kogecha"
out = (
    Path(u.Paths.project_saved_dir()).resolve()
    / "Automation"
    / ("GeoBalcony-" + time.strftime("%Y%m%d-%H%M%S"))
)
out.mkdir(parents=True)
u.log("LOD_OUTPUT " + out.as_posix())
level = u.get_editor_subsystem(u.LevelEditorSubsystem)
level.editor_set_viewport_realtime(False)
level.editor_request_begin_play()
u.EditorPythonScripting.set_keep_python_script_alive(True)
started = time.monotonic()
busy = False


def run():
    while True:
        worlds = u.EditorLevelLibrary.get_pie_worlds(False)
        if worlds:
            world = worlds[0]
            pc = u.GameplayStatics.get_player_controller(world, 0)
            if pc:
                break
        yield
    actors = u.GameplayStatics.get_all_actors_of_class
    pawn = u.GameplayStatics.get_player_pawn(world, 0)
    if pawn:
        pawn.set_actor_hidden_in_game(True)
    cam = next(a for a in actors(world, u.CameraActor) if a.get_actor_label() == "CameraActor3")
    cam.camera_component.set_editor_property("constrain_aspect_ratio", False)
    cam.camera_component.set_editor_property("field_of_view", 112.35)
    pc.set_view_target_with_blend(cam, 0)

    def cmd(s):
        u.SystemLibrary.execute_console_command(world, s, pc)

    def wait(n):
        for _ in range(n):
            yield

    def shot(label, i):
        path = out / f"{label}-{i:03}.png"
        for attempt in range(3):
            cmd(f'Shot filename="{path.as_posix()}" -nosuffix')
            yield
            while not path.exists():
                yield
            if struct.unpack(">II", path.read_bytes()[16:24]) == (1270, 1066):
                return
            # PIE may direct a startup request to the editor viewport.
            path.rename(out / f"discard-{label}-{i}-{attempt}.png")
        raise RuntimeError(f"Unexpected capture size for {path}")

    for c in [
        "Toon.Test.ViewportSize 1270 1066",
        "r.AntiAliasingMethod 4",
        "r.ScreenPercentage 67",
        "ShowFlag.MotionBlur 0",
        "t.IdleWhenNotForeground 0",
        "r.Toon.Structure.Coverage 1",
        "r.Toon.Structure.RowPitchPixels 2",
        "r.Toon.Structure.RowHeightPixels 2",
    ]:
        cmd(c)

    ac = next(a for a in actors(world, u.Actor) if a.get_actor_label() == "BP_Building_56")
    comp = next(c for c in ac.get_components_by_class(u.StaticMeshComponent) if c.get_name() == "SM_Balcony_04")
    mesh = comp.get_editor_property("static_mesh")
    u.log("PROXY PIE " + str(mesh) + " " + str(comp.get_materials()))
    trial = u.load_asset("/Game/CartoonStreet/Toon/GeoLOD/SM_Balcony_01_GeoLOD")
    if not (trial and mesh.get_name() == ("SM_Balcony_01" if original else "SM_Balcony_01_GeoLOD")):
        raise RuntimeError(
            "Failed: trial and mesh.get_name()==('SM_Balcony_01' if original else 'SM_Balcony_01_GeoLOD')"
        )

    def place(d):
        cam.set_actor_location_and_rotation(
            u.Vector(2995.94, -8902.5 + d, 1435.4), u.Rotator(pitch=0, yaw=-90, roll=0), False, True
        )

    place(1200)
    yield from wait(142)
    for k in [] if original else ["01_Near", "02_Far", "03_Silhouette"]:
        a = next(q for q in actors(world, u.CameraActor) if q.get_actor_label() == "BalconyLOD_" + k)
        pc.set_view_target_with_blend(a, 0)
        pc.player_camera_manager.set_game_camera_cut_this_frame()
        yield from wait(55)
        u.log("PROXY FOV " + str(pc.player_camera_manager.get_fov_angle()))
        yield from shot("actor", int(k[:2]))
    pc.set_view_target_with_blend(cam, 0)

    for label, mode in [("base", 1), ("geo", 0)]:
        if original:
            if label == "geo":
                if not (comp.set_static_mesh(trial)):
                    raise RuntimeError("Failed: comp.set_static_mesh(trial)")
                if not (comp.get_material(0).get_name() == "MI_KG_Wall_04"):
                    raise RuntimeError("Failed: comp.get_material(0).get_name()=='MI_KG_Wall_04'")
        else:
            comp.set_forced_lod_model(mode)
        place(890)
        cam.camera_component.set_editor_property("field_of_view", 112.35)
        pc.player_camera_manager.set_game_camera_cut_this_frame()
        yield from wait(72)
        # Same full-size balcony, dolly out, pause, shift sideways and widen the lens.
        for i in range(132):
            if i < 48:
                t = i / 47.0
                place(890 * (3280 / 890) ** (t * t * (3 - 2 * t)))
            elif i < 80:
                place(3280)
            elif i < 104:
                cam.set_actor_location_and_rotation(
                    u.Vector(2995.94 + (i - 79) * 2.5, -8902.5 + 3280, 1435.4),
                    u.Rotator(pitch=0, yaw=-90, roll=0),
                    False,
                    True,
                )
            else:
                t = min((i - 103) / 20.0, 1)
                cam.camera_component.set_editor_property("field_of_view", 112.35 + 45 * t * t * (3 - 2 * t))
            if i == 48:
                yield from wait(40)
            if i == 124:
                yield from wait(30)
            if i < 48 or i >= 104:
                yield from wait(1)
            yield from shot(label, i)
    comp.set_forced_lod_model(0)
    for d in [] if original else [2200, 3200]:
        cam.camera_component.set_editor_property("field_of_view", 112.35)
        for label, mode in [("angleA", 1), ("angleB", 0)]:
            comp.set_forced_lod_model(mode)
            cam.set_actor_location_and_rotation(
                u.Vector(2996 - d * 0.66913, -8902.5 + d * 0.74314, 1335.0),
                u.Rotator(pitch=0, yaw=-48.0, roll=0),
                False,
                True,
            )
            pc.player_camera_manager.set_game_camera_cut_this_frame()
            yield from wait(60)
            yield from shot(label, d)
    cmd("Toon.Test.ViewportSize 0 0")
    u.log("LOD_CAPTURE_PASS")


queue = run()


def tick(dt):
    global busy
    if busy:
        return
    busy = True
    try:
        if time.monotonic() - started > 750:
            raise RuntimeError("Capture timeout")
        next(queue)
        return
    except StopIteration:
        pass
    except Exception:
        u.log_error("LOD_CAPTURE_FAIL " + traceback.format_exc())
        queue.close()
    finally:
        busy = False
    u.unregister_slate_post_tick_callback(handle)
    level.editor_request_end_play()
    level.editor_set_viewport_realtime(True)
    u.EditorPythonScripting.set_keep_python_script_alive(False)


handle = u.register_slate_post_tick_callback(tick)
