"""Normal PIE frames retain history; never use HighResShot for this test.

NewMap fixture by default; -reflectioncity uses Level_Day and its saved camera.
-indirectsplitsm5 uses the stable sky provider and controlled 4% light oscillation.
-reflectiontwotone tests original lit RGB / authored dark color instead of bands;
use check_reflection_twotone_images.py on its output directory.
No map/material saves and no Computer Use capture.
"""
from pathlib import Path
import time
import struct
import unreal

args = unreal.SystemLibrary.get_command_line().lower()
city = '-reflectioncity' in args
two_tone = '-reflectiontwotone' in args
setup_name = 'verify_reflection_style_city_editor.py' if city else 'verify_reflection_style_editor.py'
source = Path(__file__).with_name(setup_name).read_text(encoding='utf-8-sig')
# Automation RunTests ends an active PIE session. Its index test runs separately.
source = source.replace("command('Automation RunTests Engine.DeferredToon.DebugViewIndices')", "pass")
exec(compile(source.split('\nphases = [', 1)[0], 'reflection_temporal_setup', 'exec'), globals())
level = unreal.get_editor_subsystem(unreal.LevelEditorSubsystem)
editor = unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem)
position = camera
if not city:
    rotation = unreal.MathLibrary.find_look_at_rotation(position, target)
unreal.log('REFLECTION_TEMPORAL_CAMERA: ' + str(position) + ' ' + str(rotation))
for volume in volumes:
    volume.set_stabilize_reflections(True)
    volume.set_reflection_style(unreal.DeferredToonReflectionStyle.TWO_TONE if two_tone else unreal.DeferredToonReflectionStyle.HARD_BANDS)
    if two_tone:
        volume.set_reflection_two_tone_threshold(.1)
        volume.set_reflection_dark_color(unreal.LinearColor(.03, .05, .08, 1))
    volume.set_reflection_detail_radius(2)
    volume.set_reflection_band_count(4)
    volume.set_reflection_band_range(.5 if city else .8)
out = Path(unreal.Paths.project_saved_dir()) / (('Automation/ReflectionTwoTone' if two_tone else 'Automation/ReflectionTemporal') + ('City' if city else 'Sky' if sm5 else 'Lumen') + '-' + time.strftime('%H%M%S'))
out.mkdir(parents=True, exist_ok=True)
unreal.log('REFLECTION_TEMPORAL_OUTPUT: ' + str(out))
capture_actor = unreal.get_editor_subsystem(unreal.EditorActorSubsystem).spawn_actor_from_class(unreal.CameraActor, position, rotation)
capture_actor.set_actor_label('ToonReflectionTemporalCamera')
capture_actor.camera_component.set_editor_property('constrain_aspect_ratio', False)
level.editor_set_viewport_realtime(False)
level.editor_request_begin_play()
unreal.EditorPythonScripting.set_keep_python_script_alive(True)
world = pc = capture_actor = None
game_volumes = []
skies = []
phase = frame = sample = 0
pending = None
busy = finished = False
started = time.monotonic()


def cmd(text):
    unreal.SystemLibrary.execute_console_command(world, text, pc)


def stable(enabled):
    for volume in game_volumes:
        volume.set_stabilize_reflections(enabled)


def debug(index):
    cmd('r.Toon.DeferredVolumes.DebugView ' + str(index))


def pose(i):
    r = unreal.Rotator(pitch=rotation.pitch, yaw=rotation.yaw + i * .08, roll=rotation.roll)
    capture_actor.set_actor_location_and_rotation(position + unreal.Vector(i * .6, i * .3, 0), r, False, True)


def sky_scale(value):
    for light, initial in skies:
        light.set_intensity(initial * value)


phases = [
    ('static-off', 24, lambda: (stable(False), debug(84)), False),
    ('static-on', 24, lambda: stable(True), False),
    ('static-off-repeat', 24, lambda: stable(False), False),
    ('accepted', 2, lambda: (stable(True), debug(85)), False),
    ('motion-off', 32, lambda: (stable(False), debug(84)), True),
    ('motion-on', 32, lambda: stable(True), True),
    ('motion-accepted', 8, lambda: debug(85), True),
    ('cut-accepted', 1, lambda: pc.player_camera_manager.set_game_camera_cut_this_frame(), False),
    ('recovered', 2, lambda: None, False),
    ('settings-reset', 1, lambda: [v.set_reflection_band_count(6) for v in game_volumes], False),
    ('settings-recovered', 2, lambda: None, False),
    ('native-history', 1, lambda: [v.set_reflection_style(unreal.DeferredToonReflectionStyle.NATIVE) for v in game_volumes], False),
    ('native-color', 1, lambda: debug(83), False),
    ('native-raw', 1, lambda: debug(80), False),
    ('restored', 2, lambda: (debug(85), [v.set_reflection_style(unreal.DeferredToonReflectionStyle.HARD_BANDS) for v in game_volumes]), False),
    ('exposure-history', 2, lambda: cmd('r.EyeAdaptation.PreExposureOverride 4'), False),
    ('tsr-history', 2, lambda: (cmd('r.EyeAdaptation.PreExposureOverride 1'), cmd('r.AntiAliasingMethod 4'), cmd('r.ScreenPercentage 67')), False),
    ('final-native', 1, lambda: (cmd('r.AntiAliasingMethod 0'), cmd('r.ScreenPercentage 100'), debug(0), [v.set_reflection_style(unreal.DeferredToonReflectionStyle.NATIVE) for v in game_volumes]), False),
    ('final-stable', 1, lambda: [v.set_reflection_style(unreal.DeferredToonReflectionStyle.HARD_BANDS) for v in game_volumes], False),
]
if not city and sm5:
    phases[3:3] = [
        ('pulse-off', 24, lambda: stable(False), False),
        ('pulse-on', 24, lambda: stable(True), False),
        ('pulse-recovered', 2, lambda: sky_scale(1), False),
    ]

if two_tone:
    def set_values(**values):
        for volume in game_volumes:
            for name, value in values.items():
                getattr(volume, 'set_' + name)(value)

    dark_a = unreal.LinearColor(.03, .05, .08, 1)
    dark_b = unreal.LinearColor(.08, .02, .04, 1)
    # Retain history acceptance/cut/motion checks; threshold changes reset binary
    # history, whereas changing the obsolete multi-band count must have no effect.
    phases = [p for p in phases if not p[0].startswith('pulse-') and not p[0].startswith('final-')]
    phases = [(name, count,
               (lambda: set_values(reflection_two_tone_threshold=.13)) if name == 'settings-reset'
               else (lambda: (debug(85), set_values(reflection_style=unreal.DeferredToonReflectionStyle.TWO_TONE))) if name == 'restored'
               else action, moving) for name, count, action, moving in phases]
    phases += [
        ('color-a', 1, lambda: (cmd('r.AntiAliasingMethod 0'), cmd('r.ScreenPercentage 100'), debug(83), stable(False), set_values(reflection_two_tone_threshold=.1, reflection_dark_color=dark_a)), False),
        ('mask-a', 1, lambda: debug(84), False),
        ('color-b', 1, lambda: (debug(83), set_values(reflection_dark_color=dark_b)), False),
        ('mask-b', 1, lambda: debug(84), False),
        ('dark-response', 1, lambda: (debug(83), set_values(reflection_two_tone_threshold=16376, reflection_dark_color=unreal.LinearColor(1, 1, 1, 1))), False),
        ('reference', 1, lambda: (debug(83), set_values(reflection_two_tone_threshold=.0001)), False),
        ('raised-threshold', 1, lambda: (debug(84), set_values(reflection_two_tone_threshold=.2)), False),
        ('color-a-stable', 1, lambda: (debug(83), stable(True), set_values(reflection_two_tone_threshold=.1, reflection_dark_color=dark_a)), False),
        ('mask-a-stable', 1, lambda: debug(84), False),
        ('reference-stable', 1, lambda: (debug(83), set_values(reflection_two_tone_threshold=.0001)), False),
        ('color-exposure', 1, lambda: (cmd('r.EyeAdaptation.PreExposureOverride 4'), stable(False), set_values(reflection_two_tone_threshold=.1)), False),
        ('mask-exposure', 1, lambda: debug(84), False),
        ('legacy-bands', 1, lambda: (cmd('r.EyeAdaptation.PreExposureOverride 1'), stable(True), set_values(reflection_style=unreal.DeferredToonReflectionStyle.HARD_BANDS, reflection_band_count=4)), False),
        ('final-native', 1, lambda: (debug(0), set_values(reflection_style=unreal.DeferredToonReflectionStyle.NATIVE)), False),
        ('final-stable', 1, lambda: set_values(reflection_style=unreal.DeferredToonReflectionStyle.TWO_TONE), False),
    ]
    if not city:
        phases += [
            ('composite-zero', 1, lambda: set_values(indirect_specular_intensity=0), False),
            ('composite-full', 1, lambda: set_values(indirect_specular_intensity=1), False),
            ('composite-half', 1, lambda: set_values(indirect_specular_intensity=.5), False),
            ('composite-no-tags', 1, lambda: set_values(indirect_specular_intensity=1, only_tagged_reflections=True), False),
        ]


def finish(ok, reason):
    global finished
    finished = True
    unreal.log(('REFLECTION_TEMPORAL_PASS: ' if ok else 'REFLECTION_TEMPORAL_FAILED: ') + reason)
    try:
        if pc is not None:
            cmd('Toon.Test.ViewportSize 0 0')
    finally:
        level.editor_request_end_play()
        level.editor_set_viewport_realtime(True)
        unreal.unregister_slate_post_tick_callback(handle)
        unreal.EditorPythonScripting.set_keep_python_script_alive(False)


def tick(delta):
    global world, pc, capture_actor, game_volumes, skies, phase, frame, sample, pending, busy
    if busy or finished:
        return
    busy = True
    try:
        if time.monotonic() - started > 900:
            raise RuntimeError('PIE capture timeout')
        if world is None:
            worlds = unreal.EditorLevelLibrary.get_pie_worlds(False)
            if not worlds:
                return
            world = worlds[0]
            pc = unreal.GameplayStatics.get_player_controller(world, 0)
            if pc is None:
                world = None
                return
            capture_actor = next(a for a in unreal.GameplayStatics.get_all_actors_of_class(world, unreal.CameraActor)
                                 if a.get_actor_label() == 'ToonReflectionTemporalCamera')
            game_volumes = [c for a in unreal.GameplayStatics.get_all_actors_of_class(world, unreal.Actor)
                            for c in a.get_components_by_class(unreal.DeferredToonVolumeComponent)]
            skies = [(a.get_component_by_class(unreal.SkyLightComponent), a.get_component_by_class(unreal.SkyLightComponent).get_editor_property('intensity'))
                     for a in unreal.GameplayStatics.get_all_actors_of_class(world, unreal.SkyLight)]
            pc.set_view_target_with_blend(capture_actor, 0)
            for text in ['r.AntiAliasingMethod 0', 'r.ScreenPercentage 100', 'Toon.Test.ViewportSize 960 540',
                         'ShowFlag.Tonemapper 0', 'ShowFlag.Bloom 0', 'ShowFlag.MotionBlur 0', 'gamma 1',
                         'r.EyeAdaptationQuality 0', 'r.EyeAdaptation.PreExposureOverride 1', 'r.Lumen.ScreenTracingSource 0',
                         't.IdleWhenNotForeground 0', 'r.Toon.DeferredVolumes.ReflectionTemporalWeight .8',
                         'r.Toon.DeferredVolumes.ReflectionHysteresis .12']:
                cmd(text)
        if pending is not None:
            if not pending.exists():
                return
            if struct.unpack('>II', pending.read_bytes()[16:24]) != (960, 540):
                pending.rename(pending.with_name('discard-' + str(time.time_ns()) + '.png'))
                pending = None
            else:
                pending = None
                sample += 1
        if phase == len(phases):
            finish(True, 'ordinary game frames captured; no assets saved')
            return
        name, count, action, moving = phases[phase]
        if frame == 0:
            pose(0)
            action()
            unreal.log('REFLECTION_TEMPORAL_PHASE: ' + name)
        frame += 1
        warmup = 360 if phase == 0 else (1 if name in ('cut-accepted', 'settings-reset') else 40)
        if frame < warmup:
            return
        if sample >= count:
            phase += 1
            sample = frame = 0
            return
        if moving:
            pose(sample)
        if name.startswith('pulse-') and name != 'pulse-recovered':
            sky_scale(.96 if sample % 2 == 0 else 1.04)
        pending = out / (name + '-' + str(sample).zfill(3) + '.png')
        if pending.exists():
            raise RuntimeError('Output must be fresh: ' + str(pending))
        cmd('Shot filename="' + str(pending) + '" -nosuffix')
    except Exception as exc:
        finish(False, str(exc))
    finally:
        busy = False


handle = unreal.register_slate_post_tick_callback(tick)
