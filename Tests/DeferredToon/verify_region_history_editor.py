"""Exercise real per-view AO/reflection history ownership in unsaved ordinary PIE.

Run SM6/D3D12 with -historylumen, or SM5/D3D11 for the SkyLight path.
check_region_history_log.py checks CPU history acceptance/reset, not per-pixel
reprojection acceptance or a claim of artifact-free city rendering. No asset saves.
"""
from pathlib import Path
import json

base = Path(__file__).with_name('verify_regions_editor.py')
exec(compile(base.read_text(encoding='utf-8-sig'), str(base), 'exec'), globals())
unreal.unregister_slate_post_tick_callback(handle)
lumen = '-historylumen' in unreal.SystemLibrary.get_command_line().lower()
out = Path(unreal.Paths.project_saved_dir()) / ('Automation/ToonRegionHistory-' + platform + '-' + time.strftime('%H%M%S'))
out.mkdir(parents=True, exist_ok=True)
unreal.log('REGION_HISTORY_OUTPUT: ' + str(out))

# A reflective floor and occluders ensure both exported inputs are produced.
reflection_material = unreal.new_object(unreal.Material)
for prop, value in [(unreal.MaterialProperty.MP_BASE_COLOR, .4),
                    (unreal.MaterialProperty.MP_ROUGHNESS, .12),
                    (unreal.MaterialProperty.MP_SPECULAR, .5),
                    (unreal.MaterialProperty.MP_AMBIENT_OCCLUSION, .5)]:
    node = unreal.MaterialEditingLibrary.create_material_expression(reflection_material, unreal.MaterialExpressionConstant)
    node.set_editor_property('r', value)
    assert unreal.MaterialEditingLibrary.connect_material_property(node, '', prop)
unreal.MaterialEditingLibrary.recompile_material(reflection_material)
floor.static_mesh_component.set_material(0, reflection_material)
sky = actor_system.spawn_actor_from_class(unreal.SkyLight, unreal.Vector(0, 0, 600))
sky.light_component.set_mobility(unreal.ComponentMobility.MOVABLE)
sky.light_component.set_editor_property('source_type', unreal.SkyLightSourceType.SLS_SPECIFIED_CUBEMAP)
sky.light_component.set_editor_property('cubemap', unreal.load_asset('/Engine/MapTemplates/Sky/DaylightAmbientCubemap'))
sky.light_component.set_editor_property('real_time_capture', False)
sky.light_component.set_intensity(1.)

a = b = None
expectations = []

def edit(field, value):
    profiles[0].set_editor_property(field, value)
    profiles[0].notify_shading_changed()

def initial():
    global a, b
    setup(2)
    a, b = sorted(game_volumes, key=lambda c: c.get_path_name())[:2]
    for c in (a, b): c.set_blend_weight(1.)
    for p in profiles:
        for field, value in {
            'output_mode': unreal.DeferredToonVolumeOutputMode.DIRECT_LIGHT_GRADE,
            'enable_outline': False,
            'other_lighting_weight': 1.,
            'override_indirect_specular': True,
            'indirect_specular_intensity': 1.,
            'reflection_style': unreal.DeferredToonReflectionStyle.HARD_BANDS,
            'reflection_band_count': 5,
            'reflection_band_range': .15,
            'stabilize_reflections': True,
            'indirect_occlusion_mode': unreal.DeferredToonIndirectOcclusionMode.HARD_TWO_TONE,
            'indirect_occlusion_strength': 1.,
            'indirect_occlusion_threshold': .8,
        }.items(): p.set_editor_property(field, value)
        p.notify_shading_changed()
    for t in [
        'r.DynamicGlobalIlluminationMethod ' + ('1' if lumen else '0'),
        'r.ReflectionMethod ' + ('1' if lumen else '0'),
        'r.Lumen.ScreenProbeGather.ShortRangeAO 1',
        'r.Toon.DeferredVolumes.AOFilterRadius 3',
        'r.Toon.DeferredVolumes.AOTemporalWeight .85',
        'r.Toon.DeferredVolumes.AOHysteresis .05',
        'log LogDeferredToonHistory Verbose',
    ]: cmd(t)
    if lumen:
        cmd('r.Toon.DeferredVolumes.AOContact 0')

def disable_a(): a.set_enabled(False)
def restore_a(): a.set_enabled(True)
def priority_b(): b.set_priority(10)
def priority_a(): b.set_priority(-1)
def hide_a(): a.set_world_location(unreal.Vector(1000000, 1000000, 1000000), False, False)
def show_a(): a.set_world_location(unreal.Vector(0, 0, 0), False, False)
def other_style():
    a.set_shared_shading_profile(profiles[1]); b.set_shared_shading_profile(profiles[1])
def original_style():
    a.set_shared_shading_profile(profiles[0]); b.set_shared_shading_profile(profiles[0])
def off(): a.set_enabled(False); b.set_enabled(False)
def on(): a.set_enabled(True); b.set_enabled(True)
def legacy():
    for c in (a,b): c.set_composition(unreal.DeferredToonVolumeComposition.ORDERED_OVERLAY)

# keep = no invalid history once the named representative is first seen;
# reset = invalidate during this phase, then recover on subsequent draws.
# Each phase also requires valid state in its final draws (except disabled).
steps = [
    ('initial', initial, 'a', 'reset', 'reset', 1, 100),
    ('disable-representative', disable_a, 'b', 'keep', 'keep', 1, 12),
    ('restore-representative', restore_a, 'a', 'keep', 'keep', 1, 12),
    ('priority-b', priority_b, 'b', 'keep', 'keep', 1, 12),
    ('priority-a', priority_a, 'a', 'keep', 'keep', 1, 12),
    ('cull-representative', hide_a, 'b', 'keep', 'keep', 1, 12),
    ('restore-visible', show_a, 'a', 'keep', 'keep', 1, 12),
    ('palette-edit', lambda: edit('reflection_dark_color', unreal.LinearColor(.2,.1,.3,1)), 'a', 'keep', 'keep', 1, 12),
    # Both assets have the same AO and reflection inputs until the edits below.
    # Changing the entire set of requesting styles must preserve both effects.
    ('compatible-style', other_style, 'a', 'keep', 'keep', 1, 12),
    ('compatible-style-return', original_style, 'a', 'keep', 'keep', 1, 12),
    ('ao-unshared', lambda: cmd('r.Toon.DeferredVolumes.ShareAO 0'), 'a', 'reset', 'keep', 1, 12),
    ('ao-shared', lambda: cmd('r.Toon.DeferredVolumes.ShareAO 1'), 'a', 'reset', 'keep', 1, 12),
    ('reflection-unshared', lambda: cmd('r.Toon.DeferredVolumes.ShareReflectionState 0'), 'a', 'keep', 'reset', 1, 12),
    ('reflection-shared', lambda: cmd('r.Toon.DeferredVolumes.ShareReflectionState 1'), 'a', 'keep', 'reset', 1, 12),
    ('ao-threshold', lambda: edit('indirect_occlusion_threshold', .7), 'a', 'reset', 'keep', 1, 12),
    ('reflection-radius', lambda: edit('reflection_detail_radius', 3.), 'a', 'keep', 'reset', 1, 12),
    ('new-style', other_style, 'a', 'reset', 'reset', 1, 12),
    ('return-expired-style', original_style, 'a', 'reset', 'reset', 1, 12),
    ('camera-cut', lambda: pc.player_camera_manager.set_game_camera_cut_this_frame(), 'a', 'reset', 'reset', 1, 12),
    ('resize', lambda: cmd('Toon.Test.ViewportSize 800 480'), 'a', 'reset', 'reset', 1, 16),
    ('resize-back', lambda: cmd('Toon.Test.ViewportSize 960 540'), 'a', 'reset', 'reset', 1, 16),
    ('disabled', off, '', 'absent', 'absent', 1, 12),
    ('reenabled', on, 'a', 'reset', 'reset', 1, 12),
    ('moving', lambda: None, 'a', 'keep', 'keep', 1, 16),
    ('legacy-overlays', legacy, 'a', 'reset', 'reset', 0, 12),
    ('legacy-remaining', disable_a, 'b', 'keep', 'keep', 0, 12),
]
if lumen:
    def filter_settings(radius, weight):
        cmd(f'r.Toon.DeferredVolumes.AOFilterRadius {radius}')
        cmd(f'r.Toon.DeferredVolumes.AOTemporalWeight {weight}')

    before_disabled = next(i for i, step in enumerate(steps) if step[0] == 'disabled')
    steps[before_disabled:before_disabled] = [
        ('ao-source-off', lambda: cmd('r.Lumen.ScreenProbeGather.ShortRangeAO 0'), 'a', 'reset', 'keep', 1, 16),
        ('ao-source-on', lambda: cmd('r.Lumen.ScreenProbeGather.ShortRangeAO 1'), 'a', 'reset', 'keep', 1, 24),
        # A live switch changes the history format. Filter-only settings must
        # leave the fixed contact kernel and its discrete history untouched.
        ('ao-contact-on', lambda: cmd('r.Toon.DeferredVolumes.AOContact 1'), 'a', 'reset', 'keep', 1, 12),
        ('ao-contact-controls', lambda: filter_settings(5, .3), 'a', 'keep', 'keep', 1, 12),
        ('ao-contact-off', lambda: cmd('r.Toon.DeferredVolumes.AOContact 0'), 'a', 'reset', 'keep', 1, 12),
        ('ao-filter-restore', lambda: filter_settings(3, .85), 'a', 'reset', 'keep', 1, 12),
    ]

def tick(dt):
    global world, pc, cam, game_volumes, phase, frame, busy
    if busy or finished: return
    busy = True
    try:
        if time.monotonic() - started > 600: raise RuntimeError('history fixture timeout')
        if world is None:
            worlds = unreal.EditorLevelLibrary.get_pie_worlds(False)
            if not worlds: return
            world = worlds[0]; pc = unreal.GameplayStatics.get_player_controller(world, 0)
            if pc is None: world = None; return
            cam = next(c for c in unreal.GameplayStatics.get_all_actors_of_class(world, unreal.CameraActor)
                       if c.get_actor_label() == 'ToonOutlineTemporalCamera')
            game_volumes = [c for actor in unreal.GameplayStatics.get_all_actors_of_class(world, unreal.Actor)
                            for c in actor.get_components_by_class(unreal.DeferredToonVolumeComponent)]
            pc.set_view_target_with_blend(cam, 0)
            for t in ['Toon.Test.ViewportSize 960 540', 'r.AntiAliasingMethod 4', 'r.ScreenPercentage 67',
                      'ShowFlag.Tonemapper 1', 'ShowFlag.Bloom 0', 'ShowFlag.MotionBlur 0',
                      'r.EyeAdaptationQuality 0', 'r.EyeAdaptation.PreExposureOverride 1', 't.IdleWhenNotForeground 0']:
                cmd(t)
        if phase == len(steps):
            (out / 'expectations.json').write_text(json.dumps(expectations, indent=2), encoding='utf-8')
            unreal.log('REGION_HISTORY_PASS: all phases rendered')
            finish(True, 'history transitions rendered; no assets saved'); return
        name, action, target, ao, reflection, region, duration = steps[phase]
        if frame == 0:
            unreal.log('REGION_HISTORY_PHASE: ' + name)
            action()
            representative = {'a': a, 'b': b}.get(target)
            expected = dict(name=name, representative=representative.get_path_name() if representative else '',
                            AO=ao, Reflection=reflection, region=region)
            expectations.append(expected)
            unreal.log('REGION_HISTORY_EXPECT: ' + json.dumps(expected))
        if name == 'moving': pose(frame)
        if frame == duration - 3 and name in ('initial', 'restore-visible', 'moving'):
            cmd('Shot filename="' + str(out / (name + '.png')) + '" -nosuffix')
        cmd('Toon.Test.DrawFrame')
        frame += 1
        if frame >= duration:
            phase += 1; frame = 0
    except Exception as error:
        unreal.log_error('REGION_HISTORY_FAILED: ' + str(error))
        finish(False, str(error))
    finally: busy = False

handle = unreal.register_slate_post_tick_callback(tick)
