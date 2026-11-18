"""AO rectangle coverage parity / GPU timing in unsaved ordinary PIE.

SM5 and SM6: default static matrix; -aocoveragecontrol replays all phases with
the reference path. -aocoverageperf measures partial/full coverage at 1080p.
-aocoveragetsr exercises moving coverage, camera motion and letterboxing.
Use -aocoveragemotion to isolate AO history from TSR reconstruction.
No user assets are saved and Computer Use is not used.
"""
from pathlib import Path
import json
base = Path(__file__).with_name('verify_region_history_editor.py')
exec(compile(base.read_text(encoding='utf-8-sig').split('\na = b = None', 1)[0], str(base), 'exec'), globals())
out = Path(unreal.Paths.convert_relative_path_to_full(unreal.Paths.project_saved_dir())) / ('Automation/ToonAOCoverage-' + platform + '-' + time.strftime('%H%M%S'))
out.mkdir(parents=True, exist_ok=True)
unreal.log('AO_COVERAGE_OUTPUT: ' + str(out))
flags = unreal.SystemLibrary.get_command_line().lower()
control, perf, tsr = ('-aocoverage'+s in flags for s in ('control','perf','tsr'))
motion = tsr or '-aocoveragemotion' in flags

# Nonuniform, deterministic native SkyLight AO crosses the hard threshold.
uv = unreal.MaterialEditingLibrary.create_material_expression(reflection_material, unreal.MaterialExpressionTextureCoordinate)
pattern = unreal.MaterialEditingLibrary.create_material_expression(reflection_material, unreal.MaterialExpressionCustom)
inp = unreal.CustomInput(); inp.set_editor_property('input_name', 'UV')
pattern.set_editor_property('inputs', [inp])
pattern.set_editor_property('output_type', unreal.CustomMaterialOutputType.CMOT_FLOAT1)
pattern.set_editor_property('code', 'return lerp(.15,.95,step(0.,sin(UV.x*40.)*sin(UV.y*40.)));')
assert unreal.MaterialEditingLibrary.connect_material_expressions(uv, '', pattern, 'UV')
assert unreal.MaterialEditingLibrary.connect_material_property(pattern, '', unreal.MaterialProperty.MP_AMBIENT_OCCLUSION)
unreal.MaterialEditingLibrary.recompile_material(reflection_material)

cases = ['partial','two-regions','overlay','feather','rotated','full','debug','disabled','no-history','radius-one']
phases = [(case,cull) for case in cases for cull in (0,1)]
if perf: phases = [(f'r{r}-{case}',c) for r in range(3) for case in ('partial','full') for c in ((0,1) if r%2==0 else (1,0))]
if motion: phases = [(case,cull) for cull in (0,1) for case in ('start','move-box','cut-after-box','move-camera','recovered')]
detail_check = '-regiondetailcheck' in flags
if detail_check:
    phases = [(name, 1) for name in ('all-near', 'mixed', 'all-far', 'strength-zero', 'detail-preview')]
active=[]

def configure_case(case, cull):
    global active
    if case == 'cut-after-box':
        pc.player_camera_manager.set_game_camera_cut_this_frame()
        return
    if case in ('move-box','move-camera','recovered'): return
    count = 2 if detail_check or case == 'two-regions' else 1
    setup(count, overlay=case == 'overlay')
    active = sorted(game_volumes, key=lambda c:c.get_path_name())[:count]
    for i,c in enumerate(active):
        c.set_blend_weight(1.)
        c.set_world_location(unreal.Vector(-220 if i==0 else 500,0,40),False,False)
        c.set_box_extent(unreal.Vector(180,250,90))
        if case == 'full': c.set_box_extent(unreal.Vector(4000,4000,4000))
        if case == 'feather': c.set_edge_falloff(.3)
        if case == 'rotated':
            c.set_world_rotation(unreal.Rotator(0,37,0),False,False)
            c.set_world_scale3d(unreal.Vector(1.5,.7,1))
    p=profiles[0]
    for key,val in dict(output_mode=unreal.DeferredToonVolumeOutputMode.DIRECT_LIGHT_GRADE,
        enable_outline=False, other_lighting_weight=0., override_indirect_specular=True,
        indirect_specular_intensity=0., indirect_occlusion_mode=unreal.DeferredToonIndirectOcclusionMode.HARD_TWO_TONE,
        indirect_occlusion_threshold=.8, indirect_occlusion_strength=0. if case in ('disabled','strength-zero') else 1.).items():
        p.set_editor_property(key,val)
    p.notify_shading_changed()
    if detail_check:
        distances = []
        for c in active:
            delta = position - c.get_world_location()
            distances.append(sum(max(abs(d) - e, 0.)**2 for d,e in zip((delta.x,delta.y,delta.z),(180,250,90)))**.5)
        assert abs(distances[0] - distances[1]) > 1
        distance = sum(distances)*.5 if case in ('mixed','detail-preview') else 1. if case == 'all-far' else 0.
        cmd('r.Toon.DeferredVolumes.RegionDetailDistance ' + str(distance))
        cmd('r.Toon.DeferredVolumes.RegionDetailHysteresis 0')
        cmd('r.Toon.DeferredVolumes.RegionDetailDebug ' + str(int(case == 'detail-preview')))
    debug(51 if case == 'debug' else 0)
    cmd('r.Toon.DeferredVolumes.AORegionCull '+str(0 if control else cull))
    cmd('r.Toon.DeferredVolumes.AOHysteresis '+('0' if case=='no-history' else '.04'))
    cmd('r.Toon.DeferredVolumes.AOFilterRadius '+('1' if case=='radius-one' else '8'))
    cam.set_actor_location_and_rotation(position,rotation,False,True)
    pc.player_camera_manager.set_game_camera_cut_this_frame()

def tick(dt):
    global world,pc,cam,game_volumes,phase,frame,busy
    if busy or finished:return
    busy=True
    try:
        if time.monotonic()-started>700:raise RuntimeError('AO coverage timeout')
        if world is None:
            worlds=unreal.EditorLevelLibrary.get_pie_worlds(False)
            if not worlds:return
            world=worlds[0];pc=unreal.GameplayStatics.get_player_controller(world,0)
            if pc is None:world=None;return
            all_actors=unreal.GameplayStatics.get_all_actors_of_class(world,unreal.Actor)
            cam=next(a for a in all_actors if a.get_actor_label()=='ToonOutlineTemporalCamera')
            game_volumes=[c for a in all_actors for c in a.get_components_by_class(unreal.DeferredToonVolumeComponent)]
            pc.set_view_target_with_blend(cam,0)
            cam.camera_component.set_editor_property('constrain_aspect_ratio',tsr)
            if tsr:cam.camera_component.set_editor_property('aspect_ratio',1.5)
            for value in ['Toon.Test.ViewportSize '+('1920 1080' if perf else '960 540'),
                'r.AntiAliasingMethod '+('4' if tsr else '0'),'r.ScreenPercentage '+('67' if tsr else '100'),
                'r.DynamicGlobalIlluminationMethod 0','r.ReflectionMethod 0','r.AmbientOcclusionLevels 0',
                'r.DistanceFieldAO 0','r.EyeAdaptationQuality 0','r.EyeAdaptation.PreExposureOverride 1',
                'ShowFlag.Tonemapper 0','ShowFlag.Bloom 0','ShowFlag.MotionBlur 0','ShowFlag.SelectionOutline 0',
                't.IdleWhenNotForeground 0','r.RDG.Debug 1','r.ProfileGPU.ShowUI 0','r.EmitDrawEvents 1',
                'r.VSync 0','t.MaxFPS 0']:
                cmd(value)
        if phase>=len(phases):
            # Moving a box exposes previously uncomputed pixels. Their cold
            # hysteresis state need not equal an always-fullscreen warm state.
            # Compare equal history initialization after the cut, and camera motion.
            if detail_check:
                unreal.log('REGION_DETAIL_IMAGES: ' + str(out))
            else:
                (out/'pairs.json').write_text(json.dumps(cases if not motion else ['start','cut-after-box','move-camera','recovered']),encoding='utf-8')
            unreal.log('AO_COVERAGE_PASS: all phases rendered; no assets saved')
            finish(True,'AO coverage complete');return
        name,cull=phases[phase]
        case=name.split('-',1)[1] if perf else name
        if frame==0:
            configure_case(case,cull)
            unreal.log(f'AO_COVERAGE_PHASE: {name}-{cull}')
        if case=='move-box' and frame<60:
            active[0].set_world_location(unreal.Vector(-220+frame*8,0,40),False,False)
        if case=='move-camera' and frame<60:pose(frame*3)
        if perf and frame in (100,130):cmd('ProfileGPU')
        if case in ('move-box','move-camera') and frame in (1,5,20,59):
            cmd('Shot filename="'+str(out/(name+'-f'+str(frame)+'-'+str(cull)+'.png'))+'" -nosuffix')
        if frame==147:cmd('Shot filename="'+str(out/(name+'-'+str(cull)+'.png'))+'" -nosuffix')
        cmd('Toon.Test.DrawFrame')
        frame+=1
        if frame>=150:phase+=1;frame=0
    except Exception as error:
        unreal.log_error('AO_COVERAGE_FAILED: '+str(error));finish(False,str(error))
    finally:busy=False

handle=unreal.register_slate_post_tick_callback(tick)
