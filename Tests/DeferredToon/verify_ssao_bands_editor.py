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
                    'r.AmbientOcclusion.Compute 0', 'r.AmbientOcclusion.Method 0',
                    'r.AmbientOcclusionMaxQuality -50', 'r.Toon.SSAO.SingleLevel 1',
                    'r.Toon.SSAO.Threshold 0.70', 't.IdleWhenNotForeground 0',
                    'ShowFlag.MotionBlur 0', 'r.Test.OverrideTimeMaterialExpressions 0'):
        cmd(command)
    for _ in range(240):
        yield
    # Only modify PIE components and transient profile copies, never the project assets.
    components = [a.get_component_by_class(ue.DeferredToonVolumeComponent)
                  for a in ue.GameplayStatics.get_all_actors_of_class(world, ue.DeferredToonVolume)]
    assert len(components) >= 2
    ao_mode = ue.DeferredToonScreenSpaceAOMode
    profiles = {}
    for c in components:
        shared = c.get_editor_property('shared_shading_profile')
        if shared:
            if shared not in profiles:
                profiles[shared] = ue.new_object(ue.DeferredToonShadingProfile)
                profiles[shared].copy_from_volume(c)
                profiles[shared].set_editor_property('override_distance_tiers', shared.get_editor_property('override_distance_tiers'))
            c.set_shared_shading_profile(profiles[shared])
    assert profiles

    def outline(strength):
        # Change only the RealtimeAO bit. Preserve the other sources on each volume.
        def mask(obj):
            sources = obj.get_editor_property('additional_outline_sources')
            return sources & ~8 if strength is None else sources | 8

        amount = 1.0 if strength is None else strength
        for profile in profiles.values():
            profile.set_editor_property('additional_outline_sources', mask(profile))
            profile.set_editor_property('outline_realtime_ao_strength', amount)
        for c in components:
            if not c.get_editor_property('shared_shading_profile'):
                c.set_additional_outline_sources(mask(c))
                c.set_outline_realtime_ao_strength(amount)

    # Isolate the original attenuation tests from the palette and ink saved in the map.
    outline(None)

    def palette(weight, deep):
        for profile in profiles.values():
            profile.set_editor_property('screen_space_ao_color_weight', weight)
            profile.set_editor_property('screen_space_ao_deep_color', deep)
        for c in components:
            if not c.get_editor_property('shared_shading_profile'):
                c.set_screen_space_ao_color_weight(weight)
                c.set_screen_space_ao_deep_color(deep)

    pigment = ue.LinearColor(0.15, 0.002, 0.03, 1.0)
    palette(0.0, pigment)
    for view, xyz, pitch, yaw, fov in (
        ('corner', (1150, -5240, 111), -8, -90, 75),
        ('front', (319.948135, -4360.346902, 180), -6, -52.2, 82),
    ):
        cam.camera_component.set_editor_property('field_of_view', float(fov))
        cam.set_actor_location_and_rotation(ue.Vector(*xyz), ue.Rotator(pitch=pitch, yaw=yaw), False, True)
        for label, mode, debug in (
            ('0', -1, 0), ('1', 1, 0), ('2', 2, 0), ('mask55_2', 2, 55),
            ('mask51_1', 1, 51), ('mask51_2', 2, 51), ('strength0', 2, 0),
            ('single', 2, 0), ('off0', -1, 0), ('off2', 2, 0),
            ('3', 3, 0), ('mask51_3', 3, 51), ('single3', 3, 0),
            ('strength0_3', 3, 0), ('off3', 3, 0),
            ('native_levels', 3, 51), ('explicit_two', 3, 51), ('automatic', 3, 51),
            ('native_color', -1, 0), ('automatic_off', -1, 0),
        ):
            levels = 0 if label.startswith('off') else 2 if label == 'explicit_two' else -1
            cmd(f'r.AmbientOcclusionLevels {levels}')
            policy = {'native_levels': 0, 'native_color': 0, 'automatic': -1, 'automatic_off': -1}
            cmd(f'r.Toon.SSAO.SingleLevel {policy.get(label, 1)}')
            cmd('r.Toon.DeferredVolumes.BatchVolumes ' + ('0' if label.startswith('single') else '1'))
            cmd('r.Toon.SSAO.Strength ' + ('0' if label.startswith('strength0') else '0.35'))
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
    cmd('r.Toon.SSAO.SingleLevel 1')
    cam.camera_component.set_editor_property('field_of_view', 90.0)
    cam.set_actor_location_and_rotation(ue.Vector(-37, -9146, 113),
                                       ue.Rotator(pitch=-8, yaw=181.5), False, True)
    for label, mode, debug in (('band', 2, 51), ('beauty', 2, 0),
                               ('binary', 3, 51), ('stable', 3, 0)):
        cmd(f'r.Toon.SSAO {mode}')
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
    # Cut directly from the rack into the wall. Keep history enabled and sample
    # both the first frame and the converged mask, then change just the cut.
    cmd('r.Toon.SSAO.Strength 0.60')
    cmd('r.Toon.DeferredVolumes.DebugView 51')
    for _ in range(60):
        yield
    cam.set_actor_location_and_rotation(ue.Vector(1207.287688, -6853.969581, 68.566835),
                                       ue.Rotator(pitch=-1.25, yaw=9.425028), False, True)
    pc.player_camera_manager.set_game_camera_cut_this_frame()
    for label, delay in (('cut', 0), ('settled', 82), ('reset', 0), ('wall', 82)):
        if label == 'reset':
            cmd('r.Toon.SSAO.Threshold 0.70')
        for _ in range(delay):
            yield
        path = out / f'{label}.png'
        cmd(f'Shot filename="{path.as_posix()}" -nosuffix')
        yield
        while not path.exists():
            yield

    def apply(threshold, strength):
        for profile in profiles.values():
            profile.set_editor_property('screen_space_ao_mode', ao_mode.STABLE_BINARY)
            profile.set_editor_property('screen_space_ao_threshold', threshold)
            profile.set_editor_property('screen_space_ao_strength', strength)
        for c in components:
            if not c.get_editor_property('shared_shading_profile'):
                c.set_screen_space_ao_mode(ao_mode.STABLE_BINARY)
                c.set_screen_space_ao_threshold(threshold)
                c.set_screen_space_ao_strength(strength)

    def record(name, override=0, batch=1):
        cmd(f'r.Toon.SSAO {override}')
        cmd(f'r.Toon.DeferredVolumes.BatchVolumes {batch}')
        pc.player_camera_manager.set_game_camera_cut_this_frame()
        for _ in range(84):
            yield
        path = out / f'controls_{name}.png'
        cmd(f'Shot filename="{path.as_posix()}" -nosuffix')
        yield
        while not path.exists():
            yield

    cmd('Toon.Test.ViewportSize 1306 730')
    cmd('r.Toon.DeferredVolumes.DebugView 0')
    for _ in range(60):
        yield
    yield from record('off', -1)
    apply(0.70, 0.60)
    yield from record('profile')
    cmd('r.Toon.DeferredVolumes.DebugView 51')
    yield from record('mask_before')
    palette(1.0, pigment)
    yield from record('mask_after')
    cmd('r.Toon.DeferredVolumes.DebugView 0')
    yield from record('palette')
    yield from record('palette_single', batch=0)
    for label, amount in (('mute', 0.0), ('light', 0.4), ('ink', 1.0)):
        outline(amount)
        yield from record(label)
    yield from record('ink_single', batch=0)
    cmd('r.Toon.DeferredVolumes.DebugView 51')
    yield from record('ink_mask')
    cmd('r.Toon.DeferredVolumes.DebugView 128')
    yield from record('contour')
    cmd('r.Toon.DeferredVolumes.DebugView 0')
    outline(None)
    palette(0.0, pigment)
    yield from record('forced', 3)
    apply(0.70, 0)
    yield from record('zero')
    apply(0.70, 0.60)
    for c in components:
        c.make_shading_local()
        assert c.get_editor_property('screen_space_ao_mode') == ao_mode.STABLE_BINARY
        assert abs(c.get_editor_property('screen_space_ao_threshold') - 0.70) < 1e-5
        assert abs(c.get_editor_property('screen_space_ao_strength') - 0.60) < 1e-5
    yield from record('local')
    # Local setters must match the shared-profile path.
    palette(1.0, pigment)
    yield from record('palette_local')
    outline(1.0)
    yield from record('ink_local')
    outline(None)
    palette(0.0, pigment)
    for c in components:
        c.set_screen_space_ao_threshold(0.2)
    yield from record('low')

    # Compare the same sampling phase across the stationary split-box cases.
    # Keep history updates active. The rack sequences above still advance normally.
    cmd('r.Test.FreezeTemporalSequences 1')
    # Two adjacent boxes in the same draw with different stable histories.
    for c in components:
        c.set_enabled(False)
    for index, c in enumerate(components[:2]):
        a = c.get_owner()
        a.set_actor_location_and_rotation(ue.Vector(1207, -6800 + (-5000 if not index else 5000), 68),
                                          ue.Rotator(), False, True)
        a.set_actor_scale3d(ue.Vector(1, 1, 1))
        c.set_box_extent(ue.Vector(5000, 5000, 5000))
        c.set_edge_falloff(0.0)
        c.set_blend_weight(1.0)
        c.set_output_mode(ue.DeferredToonVolumeOutputMode.DIRECT_LIGHT_GRADE)
        c.set_composition(ue.DeferredToonVolumeComposition.ORDERED_OVERLAY)
        c.set_screen_space_ao_strength(0.85)
        c.set_screen_space_ao_threshold(0.85 if not index else 0.2)
        c.set_enabled(True)
    yield from record('mixed')
    yield from record('single', batch=0)
    yield from record('reference', -1)
    components[0].set_screen_space_ao_threshold(0.2)
    components[1].set_screen_space_ao_threshold(0.85)
    yield from record('reverse')
    # Debug view 51 inspects one source across the viewport. Exercise the
    # actual per-volume composition to check coexistence at equal thresholds.
    cmd('r.Toon.SSAO.Threshold 0.70')
    cmd('r.Toon.SSAO.Strength 0.85')
    for c in components[:2]:
        c.set_screen_space_ao_threshold(0.70)
    yield from record('stable_all', 3)
    yield from record('dual_all', 4)
    components[0].set_screen_space_ao_mode(ao_mode.DUAL_SCALE)
    yield from record('dual_batch')
    yield from record('dual_serial', batch=0)
    components[1].set_screen_space_ao_mode(ao_mode.DUAL_SCALE)
    yield from record('dual_local')
    # Both MRT slots must reproduce their single-threshold reference. Swap
    # the two cuts and repeat with per-volume draws to cover cross-batch reuse.
    for c in components[:2]:
        c.set_screen_space_ao_threshold(0.2)
    yield from record('dual_low')
    for side in range(2):
        components[side].set_screen_space_ao_threshold(0.70)
        components[1 - side].set_screen_space_ao_threshold(0.2)
        yield from record(f'paired_{side}')
        yield from record(f'paired_serial_{side}', batch=0)
    cmd('r.Test.FreezeTemporalSequences 0')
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
