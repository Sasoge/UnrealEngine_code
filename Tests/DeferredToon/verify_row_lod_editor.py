"""Run in a disposable, offscreen Level_Day_Kogecha editor with -ExecutePythonScript.
No saves. Ordinary PIE frames retain jitter and history, unlike HighResShot.
This exercises the configured CameraActor3, registered row profiles and normal PIE jitter.
Use check_row_lod.py for the default test or check_window_groups.py for
window and far color tests on the reported output directory after PIE exits.
With -ToonOverlapTest, isolate grazing-angle rows and run check_row_overlap.py.
Use -ToonStackTest for nearly edge-on rows at 1402x1170 and the same checker.
Optional -ToonFarTiming uses the same interleaved windows for this test.
With -ToonEnvironmentTest, hold RowLOD fixed and compare environment detail
instead. Use check_environment_detail.py for these sequences.
With -ToonFarStructureTest, isolate the far filter in the street view. Use
check_far_structure.py to compare the two AA methods and the depth control.
Add -ToonFarTiming for an interleaved GPUTime CSV before taking screenshots.
With -ToonWindowTest, hold Far 1 fixed and isolate the window pass instead.
With -ToonWindowSketchTest, compare regular and hand-drawn windows. Also
capture the reference sun in PIE only, leaving the saved level untouched.
With -ToonWindowInkTest, hold the sketch shape and glass accents fixed and
compare the original rim to selective strokes. Also check the sketch-off path.
With -ToonWindowGlassTest, keep the selective rim and compare just the ink
inside the glass. Other far tests keep that ink off for reproducibility.
With -ToonFarColorTest, leave glass ink on and vary FarColorInk. Repeat
without grouped windows to test the color detector on its own.
Use -ToonWindowStabilityTest for the elevated street view and run
check_window_stability.py.
For paired balcony sides use -ToonWindowReturnsTest and check_window_returns.py.
For the street-level grille use -ToonGrilleTest and check_grille.py.
These compare grouped windows off/on. Optional -ToonFarTiming times that switch.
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


# Each comparison toggles one control and keeps earlier stages enabled.
# Later stages stay off. Preserve the old priority if flags are combined.
FAR_STAGES = (
    ('-toonfarstructuretest', 'Far'),
    ('-toonwindowtest', 'FarWindows'),
    ('-toonwindowsketchtest', 'WindowSketch'),
    ('-toonwindowinktest', 'WindowInkSparsity'),
    ('-toonwindowglasstest', 'WindowGlassInk'),
    ('-toonfarcolortest', 'FarColorInk'),
)


def far_comparison(flags):
    return next((name for flag, name in reversed(FAR_STAGES) if flag in flags), None)


def run():
    flags = u.SystemLibrary.get_command_line().lower().split()
    comparison = far_comparison(flags)
    overlap_test = '-toonoverlaptest' in flags
    stack_test = '-toonstacktest' in flags
    stability_test = '-toonwindowstabilitytest' in flags
    returns_test = '-toonwindowreturnstest' in flags
    grille_test = '-toongrilletest' in flags
    window_test = comparison not in (None, 'Far')
    sketch_test = window_test and comparison != 'FarWindows'
    width, height = (1280, 800) if comparison else (1270, 1066)
    if overlap_test:
        width, height = 852, 702
    if stack_test:
        width, height = 1402, 1170
    if stability_test:
        width, height = 970, 694
    if returns_test:
        width, height = 1400, 900
    if grille_test:
        width, height = 1390, 1140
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

    for c in [f'Toon.Test.ViewportSize {width} {height}', 'r.AntiAliasingMethod 4', 'r.ScreenPercentage 67',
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
        ready = ready + 1 if size == (width, height) else 0
        if ready == 3:
            break
    else:
        raise RuntimeError(f'PIE viewport did not settle, last capture size {size}')

    def record(label, frames, moving=False, motion=move):
        pc.player_camera_manager.set_game_camera_cut_this_frame()
        yield from wait(70)
        for i in range(frames):
            if moving:
                motion(i)
            path = out / f'{label}-{i:03}.png'
            size = yield from shot(path)
            if size != (width, height):
                raise RuntimeError(f'Unexpected capture size {size} for {path}')

    def timing(setting):
        cmd('r.VSync 0')
        cmd('t.MaxFPS 0')
        yield from wait(300)
        cmd(f'CSVProfile STARTFILE={out.name}_csv')
        cmd('CSVProfile FRAMES=2060')
        yield from wait(30)
        for i, mode in enumerate([0, 1, 1, 0, 1, 0, 0, 1] * 5):
            u.log(f'FAR_PAIR {i} {mode}')
            cmd(f'{setting} {mode}')
            yield from wait(50)
        yield from wait(95)

    if grille_test:
        setting = 'r.Toon.Structure.FarWindows'
        # 90 degrees horizontal in the editor. PIE maintains the vertical FOV.
        cam.camera_component.set_editor_property('field_of_view', 111.11103)
        origin = u.Vector(-2199.802753, -3372.792935, 2860.335300)
        target = u.Vector(-1583.53, 2421.10, 114.63)
        rotation = u.Rotator(pitch=-24.45, yaw=82.225008, roll=0)

        def door(i=0, distance=1.0):
            eye = target + (origin - target) * distance + u.Vector(-3.5*i, 0, 0)
            cam.set_actor_location_and_rotation(eye, rotation, False, True)

        cmd('r.TSR.History.ScreenPercentage 200')
        cmd('r.ScreenPercentage 92')
        door()
        if '-toonfartiming' in flags:
            yield from timing(setting)
        for mode in (0, 1):
            cmd(f'{setting} {mode}')
            for scale in (92, 83, 100, 67):
                cmd(f'r.ScreenPercentage {scale}')
                yield from record(f's{scale}_{mode}', 30 if scale in (83, 92) else 16)
            cmd('r.ScreenPercentage 92')
            yield from record(f'pan{mode}', 32, True, door)
            door()
            cmd('r.TSR.History.ScreenPercentage 100')
            yield from record(f'low{mode}', 16)
            cmd('r.TSR.History.ScreenPercentage 200')
            cmd('r.AntiAliasingMethod 2')
            cmd('r.ScreenPercentage 100')
            yield from record(f'taa{mode}', 16)
            cmd('r.AntiAliasingMethod 4')
            cmd('r.ScreenPercentage 92')
            door(distance=0.55)
            yield from record(f'mid{mode}', 16)
            door(distance=0.15)
            yield from record(f'near{mode}', 6)
            door()
        cmd(f'{setting} 2')
        yield from record('mask', 3)
        # An opaque obstacle covering the door. Only touch the disposable PIE copy.
        tile = next(a for a in actors(world, u.StaticMeshActor) if a.get_actor_label() == 'SM_FloorTile_5M_31')
        mesh = tile.static_mesh_component
        mesh.set_mobility(u.ComponentMobility.MOVABLE)
        mesh.set_cast_shadow(False)
        mesh.set_static_mesh(u.load_asset('/Engine/BasicShapes/Cube.Cube'))
        tile.set_actor_scale3d(u.Vector(1.7, .2, 2.2))
        tile.set_actor_location_and_rotation(target + (origin-target)*0.25, u.Rotator(), False, True)
        for mode in (0, 1, 2):
            cmd(f'{setting} {mode}')
            yield from record(f'cover{mode}', 4)
        cmd(f'{setting} 1')
    elif returns_test:
        setting = 'r.Toon.Structure.FarWindows'

        def facade(i=0, x=8690, y=1500, z=1275, yaw=-91.25, pitch=-3.9):
            cam.set_actor_location_and_rotation(u.Vector(x + 3*i, y, z),
                                                u.Rotator(pitch=pitch, yaw=yaw, roll=0), False, True)

        cam.camera_component.set_editor_property('field_of_view', 68)
        facade()
        cmd('r.TSR.History.ScreenPercentage 100')
        cmd('r.ScreenPercentage 62')
        cmd('r.Toon.Structure.Far 1')
        cmd('r.Toon.Structure.FarWindows 1')
        if '-toonfartiming' in flags:
            yield from timing(setting)
        for mode in (0, 1):
            cmd(f'{setting} {mode}')
            facade()
            yield from record(f'front{mode}', 24)
            yield from record(f'pan{mode}', 32, True, facade)
            facade()
            if mode:
                cmd(f'{setting} 2')
                yield from record('mask', 1)
                cmd(f'{setting} 1')
            facade(x=6290, z=1610, yaw=-70)
            yield from record(f'angle{mode}', 6)
            facade(x=8090, y=-4000, z=1200, yaw=-106, pitch=-8)
            yield from record(f'near{mode}', 6)
        facade()
        cmd('r.AntiAliasingMethod 2')
        cmd('r.ScreenPercentage 100')
        for mode in (0, 1):
            cmd(f'{setting} {mode}')
            yield from record(f'taa{mode}', 8)
        cmd('r.AntiAliasingMethod 4')
        cmd('r.ScreenPercentage 62')
        # A foreground occluder covering one return, in the disposable PIE world only.
        tile = next(a for a in actors(world, u.StaticMeshActor) if a.get_actor_label() == 'SM_FloorTile_5M_31')
        mesh = tile.static_mesh_component
        mesh.set_mobility(u.ComponentMobility.MOVABLE)
        mesh.set_cast_shadow(False)
        mesh.set_static_mesh(u.load_asset('/Engine/BasicShapes/Cube.Cube'))
        tile.set_actor_scale3d(u.Vector(1, .4, 1.6))
        tile.set_actor_location_and_rotation(u.Vector(8185, -1550, 1355), u.Rotator(), False, True)
        for mode in (0, 1):
            cmd(f'{setting} {mode}')
            yield from record(f'cover{mode}', 6)
    elif stability_test:
        setting = 'r.Toon.Structure.FarWindows'
        cam.camera_component.set_editor_property('field_of_view', 100.745)

        def elevated(i=0):
            cam.set_actor_location_and_rotation(u.Vector(3538 + .3015*i, -3457 + 2.985*i, 2085),
                                               u.Rotator(pitch=-3.764, yaw=-5.768, roll=0), False, True)

        elevated()
        for name, value in [('Far', 1), ('FarWindows', 1), ('WindowPixels', 16), ('WindowSketch', 1),
                            ('WindowInkSparsity', 1), ('WindowGlassInk', 1), ('FarColorInk', 1)]:
            cmd(f'r.Toon.Structure.{name} {value}')
        cmd('r.ScreenPercentage 100')
        if '-toonfartiming' in flags:
            yield from timing(setting)
        for scale, aa in [(100, 4), (67, 4), (100, 2)]:
            cmd(f'r.ScreenPercentage {scale}')
            cmd(f'r.AntiAliasingMethod {aa}')
            for mode in (0, 1):
                elevated()
                cmd(f'{setting} {mode}')
                yield from record(f'w{scale}_{aa}_{mode}', 32)
                yield from record(f'p{scale}_{aa}_{mode}', 40, True, elevated)

        # Cover the lower blue strip with an opaque cube in the PIE world only.
        # Reuse an off-camera actor so that no editor actor or asset is created.
        elevated()
        cmd('r.AntiAliasingMethod 4')
        tile = next(a for a in actors(world, u.StaticMeshActor) if a.get_actor_label() == 'SM_FloorTile_5M_31')
        mesh = tile.static_mesh_component
        mesh.set_mobility(u.ComponentMobility.MOVABLE)
        mesh.set_cast_shadow(False)
        mesh.set_static_mesh(u.load_asset('/Engine/BasicShapes/Cube.Cube'))
        tile.set_actor_scale3d(u.Vector(.4, 1.18, .65))
        tile.set_actor_location_and_rotation(u.Vector(4754, -3255, 1818), u.Rotator(), False, True)
        for mode in (0, 1):
            cmd(f'{setting} {mode}')
            tile.set_actor_hidden_in_game(False)
            yield from record(f'cover{mode}', 8)
            tile.set_actor_hidden_in_game(True)
            # Preserve history during the reveal. Do not call record (camera cut).
            for i in range(16):
                yield from shot(out / f'reveal{mode}-{i:03}.png')
    elif stack_test:
        cam.camera_component.set_editor_property('field_of_view', 113)
        # A camera fitted to the recording and the last saved editor pose.
        def side(y=-3598.56):
            cam.set_actor_location_and_rotation(u.Vector(2315, y, 1100),
                                               u.Rotator(pitch=5.358, yaw=7.197, roll=0), False, True)

        side()
        cmd('r.Toon.Structure.RowLOD 1')
        cmd('r.Toon.Structure.CoveragePixels 1.25')
        cmd('r.ScreenPercentage 100')
        setting = 'r.Toon.Structure.RowOverlap'
        if '-toonfartiming' in flags:
            yield from timing(setting)
        cmd(f'{setting} 1')
        for name in ('clip', 'save'):
            if name == 'save':
                cam.set_actor_location_and_rotation(u.Vector(2268.855033, -3597.132886, 1455.794424),
                                                   u.Rotator(pitch=8.800102, yaw=4.800035, roll=0), False, True)
            for scale in (100, 67):
                cmd(f'r.ScreenPercentage {scale}')
                cmd('r.Toon.Structure.RowLOD 1')
                yield from record(f'{name}{scale}', 32)
                cmd('r.Toon.Structure.RowLOD 2')
                yield from record(f'{name}{scale}D', 1)
        cmd('r.ScreenPercentage 100')
        for offset in (10, 18, 24, 36, 44, 48, 54, 68, 92, 140):
            side(-3567.5 - offset)
            yield from record(f'side{offset}', 1)
    elif overlap_test:
        setting = 'r.Toon.Structure.RowOverlap'
        cam.camera_component.set_editor_property('field_of_view', 103.57)

        def grazing(i=0):
            cam.set_actor_location_and_rotation(u.Vector(2810, -3710.15, 691.8),
                                               u.Rotator(pitch=-1.22, yaw=6.4544 + 0.05*i, roll=0), False, True)

        grazing()
        cmd('r.Toon.Structure.RowLOD 1')
        cmd('r.Toon.Structure.CoveragePixels 1.25')
        cmd('r.ScreenPercentage 100')
        if '-toonfartiming' in flags:
            yield from timing(setting)
        for aa, scale, label in [(4, 100, 'tsr100'), (4, 67, 'tsr67'), (2, 100, 'taa100')]:
            cmd(f'r.AntiAliasingMethod {aa}')
            cmd(f'r.ScreenPercentage {scale}')
            for mode in (0, 1):
                grazing()
                cmd(f'{setting} {mode}')
                yield from record(f'{label}_{mode}', 32)
                if aa == 4:
                    yield from record(f'{label}_pan{mode}', 40, True, grazing)
        cmd('r.AntiAliasingMethod 4')
        cmd('r.Toon.Structure.RowLOD 2')
        for mode in (0, 1):
            cmd(f'{setting} {mode}')
            yield from record(f'debug{mode}', 1)
        cam.set_actor_location_and_rotation(u.Vector(3620, -4180, 775), u.Rotator(pitch=0, yaw=90, roll=0), False, True)
        yield from record('front', 1)
    elif comparison:
        setting = 'r.Toon.Structure.' + comparison
        cmd('r.Toon.Structure.Far 1')
        enabled = window_test
        for _, name in FAR_STAGES[1:]:
            if name == comparison:
                enabled = False
            cmd(f'r.Toon.Structure.{name} {int(enabled)}')
        cmd('r.Toon.Structure.WindowPixels 16')

        def street(i=0):
            cam.set_actor_location_and_rotation(
                u.Vector(21.319152 - 2.47567*i, -5425.82333 - .34793*i, 1043.4447),
                u.Rotator(pitch=-1.35, yaw=98, roll=0), False, True)
            cam.camera_component.set_editor_property('field_of_view', 62)

        for c in ['r.Toon.Structure.Environment 1', 'r.Toon.Structure.EnvironmentPixels 5',
                  'r.Toon.Structure.EnvironmentStrength 0.8',
                  'r.Toon.DeferredVolumes.RegionForceTier -1', 'r.Toon.Structure.RowLOD 1']:
            cmd(c)
        if sketch_test:
            street()
            for strength in (0, 0.5, 1):
                cmd(f'{setting} {strength}')
                yield from record('saved' + str(int(strength * 100)), 1)
            lights = [comp for actor in actors(world, u.Actor)
                      for comp in actor.get_components_by_class(u.DirectionalLightComponent)]
            if len(lights) != 1:
                raise ValueError('Expected one sun in Level_Day_Kogecha')
            lights[0].set_world_rotation(u.Rotator(pitch=-55, yaw=-114, roll=0), False, True)
            yield from wait(70)
            u.log('WINDOW_SKETCH_SUN ' + str(lights[0].get_forward_vector()))
        if '-toonfartiming' in flags:
            street()
            yield from timing(setting)
        for aa, label in ((4, 'tsr'), (2, 'taa')):
            cmd(f'r.AntiAliasingMethod {aa}')
            for mode in ((0, 1, 3) if aa == 4 and not window_test else (0, 1)):
                street()
                cmd(f'{setting} {mode}')
                yield from record(label + str(mode), 32)
                yield from record(label + 'pan' + str(mode), 40, True, street)
        cmd('r.AntiAliasingMethod 4')
        views = [
                ('match', 21.319152, -5425.82333, 1043.4447, -1.35, 98, 62),
                ('north', 21.319152, -5425.82333, 1043.4447, 1.400102, 98, 45),
                ('full', 21.319152, -5425.82333, 1043.4447, 1.400102, 98, 90),
                ('street', -50.754, -8270.4, 108.3, 3.4, 0, 37)]
        if sketch_test:
            views.append(('ref', 21.319152, -5425.82333, 1043.4447, 0.05, 93.05, 62))
        for label, x, y, z, pitch, yaw, fov in views:
            cam.set_actor_location_and_rotation(u.Vector(x, y, z), u.Rotator(pitch=pitch, yaw=yaw, roll=0), False, True)
            cam.camera_component.set_editor_property('field_of_view', fov)
            if sketch_test:
                for strength in (0, 0.25, 0.5, 0.75, 1):
                    cmd(f'{setting} {strength}')
                    yield from record(label + str(int(strength * 100)), 1)
                continue
            for mode in ((0, 1, 2) if window_test else (0, 1, 3, 2)):
                cmd(f'{setting} {mode}')
                yield from record(label + str(mode), 1)
        street()
        if window_test:
            if sketch_test:
                cmd('r.Toon.Structure.FarWindows 2')
                yield from record('match2', 1)
                cmd('r.Toon.Structure.FarWindows 1')
                yield from record('return', 1)
                if comparison == 'FarColorInk':
                    cmd('r.Toon.Structure.FarWindows 0')
                    for value in (0, 1):
                        cmd(f'{setting} {value}')
                        yield from record('ungrouped' + str(value), 1)
                elif comparison in ('WindowInkSparsity', 'WindowGlassInk'):
                    cmd('r.Toon.Structure.WindowSketch 0')
                    for value in (0, 1):
                        cmd(f'{setting} {value}')
                        yield from record(('glassSquare' if comparison == 'WindowGlassInk' else 'square') + str(value), 1)
                    cmd('r.Toon.Structure.WindowSketch 1')
                cmd('r.Toon.Structure.FarWindows 2')
            # Preview paints accepted pixels green. It must never reach the
            # other tiers, old far path, or the parent-off configuration.
            for label, tier, far, env in [('near', 0, 1, 1), ('mid', 1, 1, 1), ('silhouette', 3, 1, 1),
                                          ('original', -1, 0, 1), ('off', -1, 1, 0), ('force', 2, 1, 1)]:
                cmd(f'r.Toon.DeferredVolumes.RegionForceTier {tier}')
                cmd(f'r.Toon.Structure.Far {far}')
                cmd(f'r.Toon.Structure.Environment {env}')
                yield from record(label, 1)
            cmd('r.Toon.DeferredVolumes.RegionForceTier -1')
            cmd('r.Toon.Structure.FarWindows 1')
            cmd('Toon.Test.ViewportSize 0 0')
            u.log('LOD_CAPTURE_PASS')
            return
        cmd('r.AntiAliasingMethod 0')
        cmd('r.ScreenPercentage 100')
        for label, debug, tier in [('ink', 122, -1), ('depth', 121, -1), ('near', 122, 0)]:
            cmd(f'r.Toon.DeferredVolumes.DebugView {debug}')
            cmd(f'r.Toon.DeferredVolumes.RegionForceTier {tier}')
            for mode in (0, 1):
                cmd(f'r.Toon.Structure.Far {mode}')
                yield from record(label + str(mode), 1)
            if label == 'near':
                yield from record('near_repeat', 1)
        cmd('r.Toon.Structure.Far 2')
        yield from record('near_preview', 1)
        cmd('r.Toon.Structure.Far 1')
        cmd('r.Toon.DeferredVolumes.RegionForceTier -1')
        cmd('r.Toon.DeferredVolumes.DebugView 0')
        cmd('r.ScreenPercentage 67')
    elif '-toonenvironmenttest' in flags:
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
