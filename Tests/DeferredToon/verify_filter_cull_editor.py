"""Ordinary PIE A/B for exact AO identities and reflection receiver early-outs.

Static SkyLight/cubemap fixture isolates the optimization from Lumen sampling.
Run SM5 and SM6. City Lumen/TSR timing is covered by profile_city_layers_editor
with -filterperf. No maps/materials saved; no HighResShot or Computer Use.
Repeat with -filtercontrol to compare identical sequence positions.
"""
from pathlib import Path
import json

base = Path(__file__).with_name('verify_region_history_editor.py')
exec(compile(base.read_text(encoding='utf-8-sig').split('\na = b = None', 1)[0], str(base), 'exec'), globals())
out = Path(unreal.Paths.convert_relative_path_to_full(unreal.Paths.project_saved_dir())) / ('Automation/ToonFilterCull-' + platform + '-' + time.strftime('%H%M%S'))
out.mkdir(parents=True, exist_ok=True)
unreal.log('FILTER_CULL_OUTPUT: ' + str(out))
control = '-filtercontrol' in unreal.SystemLibrary.get_command_line().lower()

# Same coverage stresses zero, partial, full and cutout receiver values.
decal_mat = unreal.new_object(unreal.Material)
decal_mat.set_editor_property('blend_mode', unreal.BlendMode.BLEND_TRANSLUCENT)
decal_mat.set_editor_property('material_domain', unreal.MaterialDomain.MD_DEFERRED_DECAL)
for prop, val in [(unreal.MaterialProperty.MP_BASE_COLOR, .4),
                  (unreal.MaterialProperty.MP_ROUGHNESS, .12)]:
    node = unreal.MaterialEditingLibrary.create_material_expression(decal_mat, unreal.MaterialExpressionConstant)
    node.set_editor_property('r', val)
    assert unreal.MaterialEditingLibrary.connect_material_property(node, '', prop)
uv = unreal.MaterialEditingLibrary.create_material_expression(decal_mat, unreal.MaterialExpressionTextureCoordinate)
shape = unreal.MaterialEditingLibrary.create_material_expression(decal_mat, unreal.MaterialExpressionCustom)
inp = unreal.CustomInput(); inp.set_editor_property('input_name', 'UV')
shape.set_editor_property('inputs', [inp])
shape.set_editor_property('output_type', unreal.CustomMaterialOutputType.CMOT_FLOAT1)
shape.set_editor_property('code', 'float2 p=(UV-.5)*2; float2 h=p-float2(.35,0); return step(dot(p,p),.8)*step(.035,dot(h,h))*lerp(.35,1.,step(0.,p.x));')
assert unreal.MaterialEditingLibrary.connect_material_expressions(uv, '', shape, 'UV')
assert unreal.MaterialEditingLibrary.connect_material_property(shape, '', unreal.MaterialProperty.MP_OPACITY)
unreal.MaterialEditingLibrary.recompile_material(decal_mat)
da = actor_system.spawn_actor_from_class(unreal.DecalActor, unreal.Vector(0,0,3), unreal.Rotator(pitch=-90,yaw=0,roll=0))
da.set_actor_label('FilterCullDecal')
decal = da.get_component_by_class(unreal.DecalComponent)
decal.set_editor_property('decal_size', unreal.Vector(15,400,500))
decal.set_editor_property('fade_screen_size', 0.)
decal.set_decal_material(decal_mat)
floor.set_actor_label('FilterCullFloor')
tag = unreal.Name('ToonReflection')
p = receiver = decal = None
cases = [('ao',51,'mesh',1), ('hard-mesh',0,'mesh',1), ('hard-decal',0,'decal',1),
         ('hard-none',0,'none',1), ('hard-all',0,'all',1), ('two-decal',0,'decal',2),
         ('diagnostic-color',83,'decal',1), ('diagnostic-bands',84,'decal',1),
         ('diagnostic-history',85,'decal',1), ('receiver',82,'decal',1)]
phases = [(name,d,r,s,c) for name,d,r,s in cases for c in (0,1)]

def configure_case(debug_id, mode, style, cull):
    receiver.set_editor_property('component_tags', [tag] if mode == 'mesh' else [])
    decal.set_editor_property('component_tags', [tag] if mode == 'decal' else [])
    p.set_editor_property('only_tagged_reflections', mode != 'all')
    p.set_editor_property('reflection_style', unreal.DeferredToonReflectionStyle.HARD_BANDS if style == 1 else unreal.DeferredToonReflectionStyle.TWO_TONE)
    p.notify_shading_changed()
    debug(debug_id)
    cmd('r.Toon.DeferredVolumes.AOIdentityCull ' + str(0 if control else cull))
    cmd('r.Toon.DeferredVolumes.ReflectionReceiverCull ' + str(0 if control else cull))
    pc.player_camera_manager.set_game_camera_cut_this_frame()

def tick(dt):
    global world, pc, cam, game_volumes, phase, frame, busy, p, receiver, decal
    if busy or finished: return
    busy = True
    try:
        if time.monotonic() - started > 600: raise RuntimeError('filter fixture timeout')
        if world is None:
            worlds = unreal.EditorLevelLibrary.get_pie_worlds(False)
            if not worlds: return
            world = worlds[0]; pc = unreal.GameplayStatics.get_player_controller(world, 0)
            if pc is None: world = None; return
            all_actors = unreal.GameplayStatics.get_all_actors_of_class(world, unreal.Actor)
            cam = next(a for a in all_actors if a.get_actor_label() == 'ToonOutlineTemporalCamera')
            receiver = next(a for a in all_actors if a.get_actor_label() == 'FilterCullFloor').static_mesh_component
            decal = next(a for a in all_actors if a.get_actor_label() == 'FilterCullDecal').get_component_by_class(unreal.DecalComponent)
            game_volumes = [c for a in all_actors for c in a.get_components_by_class(unreal.DeferredToonVolumeComponent)]
            pc.set_view_target_with_blend(cam,0)
            setup(1)
            for c in game_volumes: c.set_blend_weight(1.)
            p = profiles[0]
            for key,val in dict(output_mode=unreal.DeferredToonVolumeOutputMode.DIRECT_LIGHT_GRADE,
                enable_outline=False, override_indirect_specular=True, indirect_specular_intensity=1.,
                reflection_detail_radius=2., reflection_band_count=5, reflection_band_range=.6,
                stabilize_reflections=True, other_lighting_weight=0.,
                indirect_occlusion_mode=unreal.DeferredToonIndirectOcclusionMode.HARD_TWO_TONE,
                indirect_occlusion_threshold=.8, indirect_occlusion_strength=1.).items(): p.set_editor_property(key,val)
            p.notify_shading_changed()
            for t in ['Toon.Test.ViewportSize 960 540','r.AntiAliasingMethod 0','r.ScreenPercentage 100',
                'r.DynamicGlobalIlluminationMethod 0','r.ReflectionMethod 0','r.AmbientOcclusionLevels 0',
                'r.DistanceFieldAO 0','r.EyeAdaptationQuality 0','r.EyeAdaptation.PreExposureOverride 1',
                'ShowFlag.Tonemapper 0','ShowFlag.Bloom 0','ShowFlag.MotionBlur 0',
                't.IdleWhenNotForeground 0','r.RDG.Debug 1']:
                cmd(t)
        if phase >= len(phases):
            (out/'pairs.json').write_text(json.dumps([n for n,_,_,_ in cases]),encoding='utf-8')
            unreal.log('FILTER_CULL_PASS: all pairs rendered')
            finish(True,'filter cull rendered; no assets saved'); return
        name,d,r,s,cull = phases[phase]
        if frame == 0:
            configure_case(d,r,s,cull)
            unreal.log(f'FILTER_CULL_PHASE: {name}-{cull}')
        if frame == 97: cmd('Shot filename="' + str(out/(name+'-'+str(cull)+'.png')) + '" -nosuffix')
        cmd('Toon.Test.DrawFrame')
        frame += 1
        if frame >= 100: phase += 1; frame = 0
    except Exception as error:
        unreal.log_error('FILTER_CULL_FAILED: ' + str(error))
        finish(False,str(error))
    finally: busy = False

handle = unreal.register_slate_post_tick_callback(tick)
