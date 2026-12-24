"""Run via -ExecutePythonScript in a separate Level_Day_Kogecha editor process.

Capture only transient PIE state. The saved map must use native AO and no Lumen.
"""
import time
import traceback
from pathlib import Path
import unreal as ue

editor = ue.get_editor_subsystem(ue.UnrealEditorSubsystem)
level = ue.get_editor_subsystem(ue.LevelEditorSubsystem)
assert editor.get_editor_world().get_name() == 'Level_Day_Kogecha'
out = Path(ue.Paths.convert_relative_path_to_full(ue.Paths.project_saved_dir()))
out = out / 'Automation' / 'ToonSSAOBands' / str(time.time_ns())
out.mkdir(parents=True)


def capture():
    while True:
        worlds = ue.EditorLevelLibrary.get_pie_worlds(False)
        if worlds:
            world = worlds[0]
            pc = ue.GameplayStatics.get_player_controller(world, 0)
            if pc:
                break
        yield

    def cmd(s):
        ue.SystemLibrary.execute_console_command(world, s, pc)

    pawn = ue.GameplayStatics.get_player_pawn(world, 0)
    if pawn:
        pawn.set_actor_hidden_in_game(True)
    cameras = ue.GameplayStatics.get_all_actors_of_class(world, ue.CameraActor)
    cam = next(a for a in cameras if a.get_actor_label() == 'CameraActor3')
    cam.camera_component.set_editor_property('constrain_aspect_ratio', False)
    pc.set_view_target_with_blend(cam, 0)
    for command in ('Toon.Test.ViewportSize 2564 1344', 'r.AntiAliasingMethod 4',
                    'r.ScreenPercentage 61.8', 'r.TSR.History.ScreenPercentage 100',
                    'r.Toon.SSAO.Threshold 0.70', 't.IdleWhenNotForeground 0',
                    'ShowFlag.MotionBlur 0', 'r.Test.OverrideTimeMaterialExpressions 0'):
        cmd(command)
    for _ in range(240):
        yield
    for view, xyz, pitch, yaw, fov in (
        ('corner', (1150, -5240, 111), -8, -90, 75),
        ('front', (319.948135, -4360.346902, 180), -6, -52.2, 82),
    ):
        cam.camera_component.set_editor_property('field_of_view', float(fov))
        cam.set_actor_location_and_rotation(ue.Vector(*xyz), ue.Rotator(pitch=pitch, yaw=yaw), False, True)
        for label, mode, debug in (
            ('0', 0, 0), ('1', 1, 0), ('2', 2, 0), ('mask55_2', 2, 55),
            ('mask51_1', 1, 51), ('mask51_2', 2, 51), ('strength0', 2, 0),
            ('single', 2, 0), ('off0', 0, 0), ('off2', 2, 0),
        ):
            cmd('r.AmbientOcclusionLevels ' + ('0' if label.startswith('off') else '-1'))
            cmd('r.Toon.DeferredVolumes.BatchVolumes ' + ('0' if label == 'single' else '1'))
            cmd('r.Toon.SSAO.Strength ' + ('0' if label == 'strength0' else '0.35'))
            cmd(f'r.Toon.SSAO {mode}')
            cmd(f'r.Toon.DeferredVolumes.DebugView {debug}')
            pc.player_camera_manager.set_game_camera_cut_this_frame()
            for _ in range(90):
                yield
            path = out / f'{view}_{label}.png'
            cmd(f'Shot filename="{path.as_posix()}" -nosuffix')
            yield
            while not path.exists():
                yield
    # Use the same framing and exposure for every sample. Leave two intervening
    # ticks so an editor redraw cannot consume the next PIE screenshot request.
    cmd('Toon.Test.ViewportSize 2092 1020')
    cmd('r.Toon.SSAO.Threshold 0.65')
    cmd('r.AmbientOcclusionLevels -1')
    cmd('r.Toon.SSAO 2')
    cam.camera_component.set_editor_property('field_of_view', 90.0)
    cam.set_actor_location_and_rotation(ue.Vector(-37, -9146, 113),
                                       ue.Rotator(pitch=-8, yaw=181.5), False, True)
    for label, debug in (('band', 51), ('beauty', 0)):
        cmd(f'r.Toon.DeferredVolumes.DebugView {debug}')
        pc.player_camera_manager.set_game_camera_cut_this_frame()
        for _ in range(82):
            yield
        for i in range(18):
            path = out / f'rack_{label}_{i:02d}.png'
            cmd(f'Shot filename="{path.as_posix()}" -nosuffix')
            yield
            while not path.exists():
                yield
            yield
            yield
    cmd('Toon.Test.ViewportSize 0 0')
    ue.log(f'ToonSSAOBands captured in {out.as_posix()}')


def tick(_dt):
    global busy
    if busy:
        return
    busy = True
    try:
        if time.monotonic() - start > 480:
            raise RuntimeError('Toon SSAO capture timeout')
        next(queue)
        return
    except StopIteration:
        pass
    except Exception:
        ue.log_error(traceback.format_exc())
    finally:
        busy = False
    ue.unregister_slate_post_tick_callback(handle)
    level.editor_request_end_play()
    level.editor_set_viewport_realtime(True)
    ue.EditorPythonScripting.set_keep_python_script_alive(False)


level.editor_set_viewport_realtime(False)
level.editor_request_begin_play()
ue.EditorPythonScripting.set_keep_python_script_alive(True)
queue, start, busy = capture(), time.monotonic(), False
handle = ue.register_slate_post_tick_callback(tick)
