"""Transient outline GPU fixture. Run with -d3d11 -sm5 or -d3d12 -sm6.

Creates a blank unsaved map, planar floor, overlapping objects and a thin pole.
No user maps/materials are saved. The image checker consumes ordinary screenshots;
the final TSR captures are smoke checks, not a claim of temporal stability.
"""
import time
from pathlib import Path
import unreal

world = unreal.EditorLoadingAndSavingUtils.new_blank_map(False)
editor = unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem)
actors = unreal.get_editor_subsystem(unreal.EditorActorSubsystem)
platform = 'sm5' if '-sm5' in unreal.SystemLibrary.get_command_line().lower() else 'sm6'
out = Path(unreal.Paths.project_saved_dir()) / ('Automation/ToonOutline-' + platform)
out.mkdir(parents=True, exist_ok=True)

def command(value):
    unreal.SystemLibrary.execute_console_command(world, value)

for value in ['r.Toon.LightingShadowBuffers 1', 'r.Toon.DeferredVolumes.DebugView 0',
              'r.EyeAdaptationQuality 0', 'r.EyeAdaptation.PreExposureOverride 1',
              'r.AntiAliasingMethod 0', 'r.ScreenPercentage 100',
              'r.DynamicGlobalIlluminationMethod 0', 'r.ReflectionMethod 0',
              'r.Shadow.Virtual.SMRT.RayCountDirectional 0', 'gamma 1',
              'ShowFlag.Tonemapper 0', 'ShowFlag.Bloom 0', 'ShowFlag.MotionBlur 0',
              'ShowFlag.Grid 0']:
    command(value)

mat = unreal.new_object(unreal.Material)
for prop, value in [(unreal.MaterialProperty.MP_BASE_COLOR, .5),
                    (unreal.MaterialProperty.MP_ROUGHNESS, 1),
                    (unreal.MaterialProperty.MP_SPECULAR, 0)]:
    node = unreal.MaterialEditingLibrary.create_material_expression(mat, unreal.MaterialExpressionConstant)
    node.set_editor_property('r', value)
    assert unreal.MaterialEditingLibrary.connect_material_property(node, '', prop)
unreal.MaterialEditingLibrary.recompile_material(mat)

def mesh(kind, position, scale):
    a = actors.spawn_actor_from_class(unreal.StaticMeshActor, unreal.Vector(*position))
    c = a.get_component_by_class(unreal.StaticMeshComponent)
    c.set_mobility(unreal.ComponentMobility.MOVABLE)
    c.set_static_mesh(unreal.load_asset('/Engine/BasicShapes/' + kind))
    c.set_material(0, mat)
    a.set_actor_scale3d(unreal.Vector(*scale))
    return a

floor = mesh('Cube', (0, 0, -20), (16, 16, .4))
cube = mesh('Cube', (100, 120, 100), (2, 2, 2))
sphere = mesh('Sphere', (-120, -30, 100), (2, 2, 2))
pole = mesh('Cube', (190, -170, 160), (.06, .06, 3.2))
sun = actors.spawn_actor_from_class(unreal.DirectionalLight, unreal.Vector(0, 0, 500), unreal.Rotator(-40, -35, 0))
sun.light_component.set_mobility(unreal.ComponentMobility.MOVABLE)
sun.light_component.set_intensity(3)

va = actors.spawn_actor_from_class(unreal.DeferredToonVolume, unreal.Vector(0, 0, 0))
v = va.get_component_by_class(unreal.DeferredToonVolumeComponent)
assert not v.get_editor_property('enable_outline'), 'New volumes must not change existing rendering'
v.set_box_extent(unreal.Vector(4000, 4000, 4000))
v.set_edge_falloff(0)
v.set_output_mode(unreal.DeferredToonVolumeOutputMode.DIRECT_LIGHT_GRADE)
v.set_base_color_weight(0)
v.set_lit_color_replace_weight(1)
v.set_shadow_color_replace_weight(1)
v.set_other_lighting_weight(0)
v.set_direct_specular_style(unreal.DeferredToonDirectSpecularStyle.NATIVE)
v.set_shadow_texture_weight(0)
v.set_use_light_bands(True)
v.set_debug_view(unreal.DeferredToonDebugView.CONSOLE_GLOBAL)

def palette(equal=False):
    # DirectLightGrade scales lit bands by light response; equal RGB alone
    # defines equivalent bands only in the fixed-palette recomposition mode.
    mode = unreal.DeferredToonVolumeOutputMode
    v.set_output_mode(mode.TOON_RECOMPOSE if equal else mode.DIRECT_LIGHT_GRADE)
    bands = []
    for index, (minimum, value, color) in enumerate([
        (0, 0, (.12, .09, .32)), (.15, .3, (.22, .20, .45)),
        (.5, .6, (.55, .46, .30)), (1.2, 1, (.85, .72, .43))]):
        band = unreal.DeferredToonLightBand()
        band.set_editor_property('min_response', minimum)
        band.set_editor_property('value', value)
        band.set_editor_property('override_color', True)
        band.set_editor_property('color', unreal.LinearColor(*((.4,.4,.4) if equal else color), 1))
        band.set_editor_property('shadow_mapping_weight', 0)
        bands.append(band)
    v.set_light_bands(bands)

def outline(enabled=True, width=2, opacity=1, silhouette=True, bands=True):
    v.set_outline_settings(enabled, unreal.LinearColor(.012,.008,.006,1), width, opacity, silhouette, bands, .02)

def debug(index):
    command('r.Toon.DeferredVolumes.DebugView ' + str(index))

camera = unreal.Vector(-650, -850, 520)
editor.set_level_viewport_camera_info(camera, unreal.MathLibrary.find_look_at_rotation(camera, unreal.Vector(0,0,70)))
palette()
outline(False)
secondary = None

def overlap():
    global secondary
    a = actors.spawn_actor_from_class(unreal.DeferredToonVolume, unreal.Vector(-150,0,0))
    secondary = a.get_component_by_class(unreal.DeferredToonVolumeComponent)
    secondary.set_box_extent(unreal.Vector(180,4000,4000))
    secondary.set_priority(-1)
    secondary.set_output_mode(v.get_editor_property('output_mode'))
    secondary.set_other_lighting_weight(0)
    secondary.set_light_bands(v.get_editor_property('light_bands'))
    secondary.set_use_light_bands(True)
    secondary.set_base_color_weight(0)
    secondary.set_lit_color_replace_weight(1)
    secondary.set_shadow_color_replace_weight(1)
    secondary.set_outline_settings(False, unreal.LinearColor(0,0,0,1),2,1,True,True,.02)

phases = [
    ('baseline', [lambda: debug(0)]),
    ('outlined', [outline]),
    ('mask', [lambda: debug(120)]),
    ('silhouette', [lambda: debug(121)]),
    ('bands', [lambda: debug(122)]),
    ('regions', [lambda: debug(123)]),
    ('owner', [lambda: debug(124)]),
    ('thin', [lambda: outline(width=1), lambda: debug(120)]),
    ('quarter', [lambda: outline(width=.25)]),
    ('half', [lambda: outline(width=.5)]),
    ('zero-width', [lambda: outline(width=0)]),
    ('thick', [lambda: outline(width=3)]),
    ('widest', [lambda: outline(width=4)]),
    ('old-debug-on', [lambda: debug(21)]),
    ('old-debug-off', [lambda: outline(False)]),
    ('zero-opacity', [lambda: outline(opacity=0), lambda: debug(0)]),
    ('disabled', [lambda: outline(False)]),
    ('equal-bands', [lambda: palette(True), outline, lambda: debug(122)]),
    ('equal-regions', [lambda: debug(123)]),
    ('overlap-bands', [overlap, lambda: debug(122)]),
    ('overlap-owner', [lambda: debug(124)]),
    ('overlap-normal', [lambda: debug(0)]),
    ('restored', [lambda: secondary.set_enabled(False), palette, outline]),
    ('tsr', [lambda: command('r.AntiAliasingMethod 4'), lambda: command('r.ScreenPercentage 67')]),
    ('tsr-mask', [lambda: debug(120)]),
    ('half-resolution', [lambda: command('r.ScreenPercentage 50'), lambda: debug(0)]),
    ('resized-mask', [lambda: debug(120)]),
]
phase = frame = 0
capture = None
busy = finished = False
started = time.monotonic()
unreal.EditorPythonScripting.set_keep_python_script_alive(True)

def tick(delta):
    global phase, frame, capture, busy, finished
    if busy or finished: return
    busy = True
    try:
        if time.monotonic() - started > 420: raise RuntimeError('capture timeout')
        if capture is not None and not capture.is_task_done(): return
        if phase == len(phases):
            finished = True
            unreal.log('OUTLINE_GPU_PASS: all phases rendered; no assets saved')
            unreal.unregister_slate_post_tick_callback(handle)
            unreal.EditorPythonScripting.set_keep_python_script_alive(False)
            return
        name, actions = phases[phase]
        if frame == 0:
            for action in actions: action()
            unreal.log('OUTLINE_PHASE: ' + name)
        frame += 1
        if frame == 45:
            capture = unreal.AutomationLibrary.take_high_res_screenshot(800 if name == 'resized-mask' else 960, 450 if name == 'resized-mask' else 540, str(out / (name + '.png')))
            assert capture.is_valid_task()
        if frame >= 55:
            phase += 1
            frame = 0
    except Exception as exc:
        finished = True
        unreal.log_error('OUTLINE_GPU_FAILED: ' + str(exc))
        unreal.unregister_slate_post_tick_callback(handle)
        unreal.EditorPythonScripting.set_keep_python_script_alive(False)
    finally:
        busy = False

handle = unreal.register_slate_post_tick_callback(tick)
