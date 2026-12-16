"""Run in a disposable, offscreen Level_Day_Kogecha editor with -ExecutePythonScript.
No saves. Ordinary PIE frames retain jitter and history, unlike HighResShot.
Run check_distance_motion.py on the reported output directory after PIE exits.
"""
from pathlib import Path
import struct
import time
import traceback
import unreal as u

assert u.get_editor_subsystem(u.UnrealEditorSubsystem).get_editor_world().get_name() == 'Level_Day_Kogecha'
out = Path(u.Paths.project_saved_dir()).resolve() / 'Automation' / ('ToonDistance-' + time.strftime('%Y%m%d-%H%M%S'))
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
    cam.camera_component.set_editor_property('field_of_view', 64.)
    pc.set_view_target_with_blend(cam, 0)

    def pose(x=0, y=0, yaw=0):
        cam.set_actor_location_and_rotation(u.Vector(-50.754+x, -8270.4+y, 108.3),
                                            u.Rotator(pitch=3.4, yaw=yaw, roll=0), False, True)

    def cmd(s):
        u.SystemLibrary.execute_console_command(world, s, pc)

    def cv(s):
        cmd('r.Toon.DeferredVolumes.' + s)

    def wait(n):
        for _ in range(n):
            yield

    def shot(label, i):
        path = out / f'{label}-{i:03}.png'
        for attempt in range(3):
            cmd(f'Shot filename="{path.as_posix()}" -nosuffix')
            yield
            while not path.exists():
                yield
            if struct.unpack('>II', path.read_bytes()[16:24]) == (1280, 720):
                return
            # PIE may direct a startup request to the editor viewport.
            path.rename(out / f'discard-{label}-{i}-{attempt}.png')
        raise RuntimeError(f'Unexpected capture size for {path}')

    pose()
    for c in ['Toon.Test.ViewportSize 1280 720', 'r.AntiAliasingMethod 4', 'r.ScreenPercentage 67',
              'ShowFlag.MotionBlur 0', 't.IdleWhenNotForeground 0']:
        cmd(c)
    for c in ['FarImageMode 2', 'RegionForceTier -1', 'DebugView 0', 'RegionDetailDebug 0']:
        cv(c)
    yield from wait(180)
    yield from shot('warmup', 0)

    # Forward travel, lateral parallax past the front of the block, rapid
    # turn away and back. Freeze at each endpoint to measure recovery.
    for mode, width in [('hard', 0), ('smooth', 0.15)]:
        cv(f'RegionTransition {width}')
        for path, n in [('forward', 64), ('strafe', 40), ('turn', 24)]:
            u.log(f'LOD_PHASE {mode} {path}')
            def move(t):
                if path == 'forward':
                    pose(3100*t)
                elif path == 'strafe':
                    pose(0, -420 + 840*t, -12)
                else:
                    pose(0, 0, 156 * (1 - abs(2*t-1)))
            move(0)
            pc.player_camera_manager.set_game_camera_cut_this_frame()
            yield from wait(55)
            for i in range(n+1):
                move(i/n)
                yield from shot(mode+'-'+path, i)
            for i in range(12):
                yield from shot(mode+'-'+path+'-hold', i)
            yield from wait(38)
            yield from shot(mode+'-'+path+'-settled', 0)

    # Move only the thresholds across the same distant building. Disable
    # temporal AA so a single frame pop cannot be hidden by TSR.
    pose()
    cam.camera_component.set_editor_property('field_of_view', 37.)
    cmd('r.AntiAliasingMethod 0')
    cmd('r.ScreenPercentage 100')
    yield from wait(48)
    ctrl = actors(world, u.DeferredToonDistanceController)[0]
    comp = ctrl.get_component_by_class(u.DeferredToonDistanceComponent)
    profile = comp.get_editor_property('profile')
    names = ['middle_start_meters', 'far_start_meters', 'silhouette_start_meters']
    defaults = [profile.get_editor_property(k) for k in names]
    u.log('LOD_METERS ' + str(defaults))

    def cuts(values):
        for prop, val in zip(names, values):
            profile.set_editor_property(prop, float(val))
    # The native backlit test wall has almost no near-only contribution.
    # Exercise the indirect layer with a temporary high-contrast tint.
    # Use the PIE volume's actual profile. EditorAssetLibrary is unavailable in PIE.
    style = next(v.get_editor_property('shared_shading_profile')
                 for a in actors(world, u.Actor) if a.get_actor_label() == 'DeferredToonVolume'
                 for v in a.get_components_by_class(u.DeferredToonVolumeComponent))
    u.log('LOD_STYLE ' + style.get_path_name())
    probe = dict(override_indirect_diffuse=True, indirect_diffuse_intensity=0.32,
                 indirect_diffuse_color_replace_weight=1.0,
                 indirect_diffuse_color=u.LinearColor(0.85, 0.33, 0.1, 1),
                 indirect_diffuse_dark_color=u.LinearColor(0.85, 0.33, 0.1, 1))
    saved = {key: style.get_editor_property(key) for key in probe}

    def set_style(values):
        for key, value in values.items():
            style.set_editor_property(key, value)
    try:
        for mode, width in [('hard', 0), ('smooth', 0.15)]:
            cv(f'RegionTransition {width}')
            for k in range(3):
                if k < 2:
                    set_style(probe if k == 0 else saved)
                u.log(f'LOD_SWEEP {mode} {k}')
                for i in range(25):
                    limits = [8, 20][:k] + [102-2*i] + [155, 190][k:]
                    cuts(limits)
                    yield from wait(16 if i == 0 else 3)
                    yield from shot(mode+'-cut'+str(k), i)
            cv('RegionDetailDebug 1')
            for i, limits in enumerate([(16,37,76), (76,76,150), (18,76,76), (76,76,76)]):
                cuts(limits)
                yield from wait(8)
                yield from shot(mode+'-tier', i)
            for i in range(4):
                cv('RegionForceTier '+str(i))
                yield from wait(5)
                yield from shot(mode+'-fixed', i)
            cv('RegionForceTier -1')
            cv('RegionDetailDebug 0')
    finally:
        set_style(saved)
        cuts(defaults)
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
