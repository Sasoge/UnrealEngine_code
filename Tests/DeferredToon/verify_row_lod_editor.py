"""Run in a disposable, offscreen Level_Day_Kogecha editor with -ExecutePythonScript.
No saves. Ordinary PIE frames retain jitter and history, unlike HighResShot.
This exercises the configured CameraActor3, registered row profiles and normal PIE jitter.
Run check_row_lod.py on the reported output directory after PIE exits.
With -ToonEnvironmentTest, hold RowLOD fixed and compare environment detail
instead. Use check_environment_detail.py for these sequences.
"""
from pathlib import Path
import struct
import time
import traceback
import unreal as u

assert u.get_editor_subsystem(u.UnrealEditorSubsystem).get_editor_world().get_name() == 'Level_Day_Kogecha'
out = Path(u.Paths.project_saved_dir()).resolve() / 'Automation' / ('ToonRows-' + time.strftime('%Y%m%d-%H%M%S'))
out.mkdir(parents=True)
u.log('LOD_OUTPUT ' + out.as_posix())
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
    cam = next(a for a in actors(world, u.CameraActor) if a.get_actor_label() == 'CameraActor3')
    cam.camera_component.set_editor_property('constrain_aspect_ratio', False)
    cam.camera_component.set_editor_property('field_of_view', 112.35)
    pc.set_view_target_with_blend(cam, 0)

    def cmd(s):
        u.SystemLibrary.execute_console_command(world, s, pc)

    def wait(n):
        for _ in range(n):
            yield

    def shot(path):
        cmd(f'Shot filename="{path.as_posix()}" -nosuffix')
        yield
        while not path.exists():
            yield
        with path.open('rb') as png:
            return struct.unpack_from('>II', png.read(24), 16)

    for c in ['Toon.Test.ViewportSize 1270 1066', 'r.AntiAliasingMethod 4', 'r.ScreenPercentage 67',
              'ShowFlag.MotionBlur 0', 't.IdleWhenNotForeground 0', 'r.Toon.Structure.Coverage 1',
              'r.Toon.Structure.RowPitchPixels 2', 'r.Toon.Structure.RowHeightPixels 2']:
        cmd(c)

    def move(i):
        cam.set_actor_location_and_rotation(u.Vector(1400.39 + .302*i, -8449.44 + .953*i, 567.16),
                                            u.Rotator(pitch=.986, yaw=-17.569, roll=0), False, True)

    move(0)
    yield from wait(140)
    # After a cold load the editor viewport can intercept several Shot requests.
    # Let it settle before measuring consecutive frames, especially during pans.
    probes = out / 'viewport-check'
    probes.mkdir()
    ready = 0
    for attempt in range(24):
        size = yield from shot(probes / f'{attempt:02}.png')
        ready = ready + 1 if size == (1270, 1066) else 0
        if ready == 3:
            break
    else:
        raise RuntimeError(f'PIE viewport did not settle, last capture size {size}')

    def record(label, frames, moving=False):
        pc.player_camera_manager.set_game_camera_cut_this_frame()
        yield from wait(70)
        for i in range(frames):
            if moving:
                move(i)
            path = out / f'{label}-{i:03}.png'
            size = yield from shot(path)
            if size != (1270, 1066):
                raise RuntimeError(f'Unexpected capture size {size} for {path}')

    if '-toonenvironmenttest' in u.SystemLibrary.get_command_line().lower().split():
        cmd('r.Toon.Structure.RowLOD 1')
        cmd('r.Toon.Structure.EnvironmentPixels 5')
        cmd('r.Toon.Structure.EnvironmentStrength 0.8')
        cameras = [('street', 1400.39, -8449.44, 567.16, .986, -17.569),
                   ('wires', 1540, -8250, 246, 25, -145),
                   ('tree', 1210, -8220, 172, 9, 19),
                   ('facade', 2430, -7990, 260, 8, -115),
                   ('crossing', 720, -8090, 135, 10, -168)]
        for label, x, y, z, pitch, yaw in cameras:
            cam.set_actor_location_and_rotation(u.Vector(x, y, z), u.Rotator(pitch=pitch, yaw=yaw, roll=0), False, True)
            for mode in (0, 1, 2):
                cmd(f'r.Toon.Structure.Environment {mode}')
                yield from record(label + str(mode), 1 if mode == 2 else 32)
        for aa, label in ((4, 'move'), (2, 'taa')):
            cmd(f'r.AntiAliasingMethod {aa}')
            for mode in (0, 1):
                move(0)
                cmd(f'r.Toon.Structure.Environment {mode}')
                yield from record(label + str(mode), 48 if aa == 4 else 32, moving=aa == 4)
        cmd('r.Toon.Structure.Environment 1')
    else:
        # Isolate the original analytic row comparison even on an opted-in map.
        cmd('r.Toon.Structure.Environment 0')
        for label, mode, aa in [('stop0', 0, 4), ('stop1', 1, 4), ('pan0', 0, 4), ('pan1', 1, 4),
                                ('tiers', 2, 4), ('off', 0, 2), ('on', 1, 2)]:
            cmd('r.AntiAliasingMethod ' + str(aa))
            cmd('r.Toon.Structure.RowLOD ' + str(mode))
            move(0)
            moving = label.startswith('pan')
            yield from record(label, 48 if moving else 1 if mode == 2 else 32, moving)
    cmd('r.AntiAliasingMethod 4')
    cmd('r.Toon.Structure.RowLOD 1')
    cmd('Toon.Test.ViewportSize 0 0')
    u.log('LOD_CAPTURE_PASS')


queue = run()


def tick(dt):
    global busy
    if busy:
        return
    busy = True
    try:
        if time.monotonic() - started > 750:
            raise RuntimeError('Capture timeout')
        next(queue)
        return
    except StopIteration:
        pass
    except Exception:
        u.log_error('LOD_CAPTURE_FAIL ' + traceback.format_exc())
        queue.close()
    finally:
        busy = False
    u.unregister_slate_post_tick_callback(handle)
    level.editor_request_end_play()
    level.editor_set_viewport_realtime(True)
    u.EditorPythonScripting.set_keep_python_script_alive(False)


handle = u.register_slate_post_tick_callback(tick)
