"""Legacy/batch image and GPU comparisons. Unsaved fixture or -outlinecity.
Run -d3d12 -sm6 and -d3d11 -sm5 with RenderDoc auto-attach disabled.
Uses ordinary PIE frames; no Computer Use and no user asset saves.
"""
from pathlib import Path
import time
base = Path(__file__).with_name('verify_outline_temporal_editor.py')
exec(compile(base.read_text(encoding='utf-8-sig'), str(base), 'exec'), globals())
out = Path(unreal.Paths.project_saved_dir()) / ('Automation/ToonVolumeBatch-' + ('city' if city else 'fixture') + '-' + time.strftime('%H%M%S'))
out.mkdir(parents=True, exist_ok=True)
unreal.log('VOLUME_BATCH_OUTPUT: ' + str(out))

# Add before PIE starts. Distinct palettes, fractional blend and overlapping boxes.
actor_system = unreal.get_editor_subsystem(unreal.EditorActorSubsystem)
for i in range(1, 9):
    a = actor_system.spawn_actor_from_class(unreal.DeferredToonVolume, unreal.Vector(i*35-160, 0, 0))
    a.set_actor_label('BatchTestVolume' + str(i))
    c = a.get_component_by_class(unreal.DeferredToonVolumeComponent)
    c.set_priority(-i)
    c.set_box_extent(unreal.Vector(200+i*10, 4000, 4000) if not city else unreal.Vector(100000,100000,100000))
    c.set_edge_falloff(.15)
    c.set_output_mode(unreal.DeferredToonVolumeOutputMode.DIRECT_LIGHT_GRADE)
    c.set_base_color_weight(0)
    c.set_lit_color_replace_weight(1)
    c.set_shadow_color_replace_weight(1)
    c.set_other_lighting_weight(.2)
    c.set_blend_weight(.35)
    c.set_use_light_bands(True)
    bands=[]
    for j,(threshold,value) in enumerate([(0,0),(.2,.3),(.6,.6),(1.2,1)]):
        b=unreal.DeferredToonLightBand()
        b.set_editor_property('min_response',threshold)
        b.set_editor_property('value',value)
        b.set_editor_property('override_color',True)
        b.set_editor_property('color',unreal.LinearColor(.05+.03*i+.08*j,.08+.035*i+.05*j,.12+.06*j,1))
        b.set_editor_property('shadow_mapping_weight',1 if j==0 else 0)
        bands.append(b)
    c.set_light_bands(bands)
    c.set_shadow_texture(unreal.load_asset('/Engine/EngineResources/DefaultTexture' if i%2 else '/Engine/EngineResources/WhiteSquareTexture'))
    c.set_shadow_texture_weight(.4)
    c.set_shadow_texture_tiling(unreal.Vector2D(2+i,2+i))
    c.set_outline_settings(i%2==0,unreal.LinearColor(0,0,0,1),2,1,True,True,.02)
    c.set_additional_outline_sources(63)
    c.set_debug_view(unreal.DeferredToonDebugView.CONSOLE_GLOBAL)

def configure(n, batch, share=1, debug_id=0, ao=False):
    cmd('r.RDG.Events 3')
    cmd('r.Test.OverrideTimeMaterialExpressions 0')
    cmd('r.Toon.DeferredVolumes.MaxVisible 16')
    cmd('r.Toon.DeferredVolumes.BatchVolumes '+str(batch))
    cmd('r.Toon.DeferredVolumes.BatchSize 4')
    cmd('r.Toon.DeferredVolumes.ShareAO '+str(share))
    cmd('r.Toon.DeferredVolumes.CullVolumes 1')
    debug(debug_id)
    for i,c in enumerate(sorted(game_volumes,key=lambda c:c.get_path_name())):
        c.set_enabled(i<n)
        c.set_stabilize_outlines(False)
        if ao:
            c.set_indirect_occlusion_mode(unreal.DeferredToonIndirectOcclusionMode.HARD_TWO_TONE)
            c.set_indirect_occlusion_strength(1)
            c.set_indirect_occlusion_threshold(.7)
    pc.player_camera_manager.set_game_camera_cut_this_frame()

phases=[]
for n in (1,2,4,8,9):
    for mode in (0,1):
        phases.append((f'n{n}-batch{mode}',1,lambda n=n,m=mode:configure(n,m),False))
for debug_id in (120,124,125,126,21):
    for mode in (0,1):
        phases.append((f'debug{debug_id}-batch{mode}',1,lambda d=debug_id,m=mode:configure(4,m,debug_id=d),False))
for mode in (0,1):
    phases.append((f'moving-batch{mode}',8,lambda m=mode:configure(4,m),True))

def mixed_modes(batch, outlines):
    configure(4,batch)
    modes=(unreal.DeferredToonVolumeOutputMode.NATIVE_COMPOSITE,
           unreal.DeferredToonVolumeOutputMode.REPLACE,
           unreal.DeferredToonVolumeOutputMode.TOON_RECOMPOSE,
           unreal.DeferredToonVolumeOutputMode.DIRECT_LIGHT_GRADE)
    for i,c in enumerate(sorted(game_volumes,key=lambda c:c.get_path_name())):
        c.set_output_mode(modes[i%4])
        c.set_outline_settings(outlines,unreal.LinearColor(0,0,0,1),2,1,True,True,.02)
        c.set_additional_outline_sources(0)

for outlines in (False,True):
    for mode in (0,1):
        phases.append((f'mixed-outline{int(outlines)}-batch{mode}',1,
                       lambda m=mode,o=outlines:mixed_modes(m,o),False))

def tsr_mode(batch):
    configure(4,batch)
    cmd('r.AntiAliasingMethod 4')
    cmd('r.ScreenPercentage 67')
    cmd('ShowFlag.Tonemapper 1')
    for c in game_volumes:
        c.set_output_mode(unreal.DeferredToonVolumeOutputMode.DIRECT_LIGHT_GRADE)
        c.set_stabilize_outlines(True)
        c.set_additional_outline_sources(63)
for mode in (0,1):
    phases.append((f'tsr-batch{mode}',1,lambda m=mode:tsr_mode(m),False))
    phases.append((f'tsr-moving-batch{mode}',8,lambda:None,True))

if '-batchao' in unreal.SystemLibrary.get_command_line().lower():
    def ao_settings(n, share, different=False):
        configure(n,1,share=share,ao=True)
        for i,c in enumerate(sorted(game_volumes,key=lambda c:c.get_path_name())):
            c.set_indirect_occlusion_threshold(.7 if not different else .5+.03*i)
    phases=[]
    for different in (False,True):
        for share in (0,1):
            phases.append((f'ao-different{int(different)}-share{share}',1,lambda s=share,d=different:ao_settings(4,s,d),False))
            phases.append((f'ao-mask-different{int(different)}-share{share}',1,lambda:debug(51),False))

if '-batchperf' in unreal.SystemLibrary.get_command_line().lower():
    phases=[]
    for repeat in range(3):
        for n in (1,2,4,8):
            for mode in (0,1):
                phases.append((f'perf{repeat}-n{n}-batch{mode}',1,lambda n=n,m=mode:configure(n,m),False))

if '-batchcull' in unreal.SystemLibrary.get_command_line().lower():
    def cull_settings(enabled, diagnostic=False, empty=False):
        configure(4,1,debug_id=21 if diagnostic else 0)
        cmd('r.Toon.DeferredVolumes.CullVolumes '+str(enabled))
        ordered=sorted(game_volumes,key=lambda c:c.get_path_name())
        ordered[1].set_blend_weight(0)
        ordered[2].set_world_location(unreal.Vector(10000000,10000000,10000000),False,False)
        if empty:
            for c in ordered:c.set_blend_weight(0)
    phases=[]
    for diagnostic,empty in ((False,False),(True,False),(False,True)):
        for enabled in (0,1):
            phases.append((f'cull-debug{int(diagnostic)}-empty{int(empty)}-cull{enabled}',1,
                           lambda e=enabled,d=diagnostic,z=empty:cull_settings(e,d,z),False))

# GPU capture follows warmup for each batch, not during shader compilation.
unreal.unregister_slate_post_tick_callback(handle)
src=base.read_text(encoding='utf-8-sig')
tick_src=src[src.index('def tick(dt):'):src.index('handle=unreal.register_slate_post_tick_callback(tick)')]
tick_src=tick_src.replace('>600:', '>1200:')
tick_src=tick_src.replace('frame+=1', "cmd('Toon.Test.DrawFrame')\n        frame+=1")
tick_src=tick_src.replace('frame+=1', "frame+=1\n        if frame==2: cmd('r.RDG.Events 3');cmd('r.EmitDrawEvents 1');cmd('r.ProfileGPU.ShowUI 0')\n        if frame==100: cmd('ProfileGPU')")
tick_src=tick_src.replace("(240 if phase==0 else 1 if name in ('cut','settings-reset') else 40)", '160')
exec(compile(tick_src,str(base),'exec'),globals())
handle=unreal.register_slate_post_tick_callback(tick)
