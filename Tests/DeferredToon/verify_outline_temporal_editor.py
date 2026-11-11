"""Ordinary PIE outline captures: history acceptance, cuts, movement and TSR.

-outlinecity uses the loaded city map; otherwise creates the unsaved outline fixture.
No Computer Use, HighResShot, or asset saves. Output is a fresh timestamp folder.
"""
from pathlib import Path
import time
import struct
import unreal
city='-outlinecity' in unreal.SystemLibrary.get_command_line().lower()
if city:
    src=Path(__file__).with_name('verify_reflection_style_city_editor.py').read_text(encoding='utf-8-sig')
    exec(compile(src.split('\nphases = [',1)[0],'outline_city_setup','exec'),globals())
    v.set_reflection_style(unreal.DeferredToonReflectionStyle.HARD_BANDS)
else:
    src=Path(__file__).with_name('verify_outline_editor.py').read_text(encoding='utf-8-sig')
    exec(compile(src.split('\nphases = [',1)[0],'outline_temporal_setup','exec'),globals())
    volumes=[v]
position,rotation=editor.get_level_viewport_camera_info()
unreal.log('OUTLINE_TEST_CAMERA: '+str(position)+' '+str(rotation))
for volume in volumes:
    volume.set_outline_settings(True,unreal.LinearColor(.015,.01,.008,1),2,1,True,True,.02)
    volume.set_additional_outline_sources(63 if city else 0)
    volume.set_stabilize_outlines(True)
    volume.set_debug_view(unreal.DeferredToonDebugView.CONSOLE_GLOBAL)
out=Path(unreal.Paths.project_saved_dir())/('Automation/ToonOutlineMotion'+('City' if city else 'Fixture')+'-'+time.strftime('%H%M%S'))
out.mkdir(parents=True,exist_ok=True)
unreal.log('OUTLINE_TEMPORAL_OUTPUT: '+str(out))
level=unreal.get_editor_subsystem(unreal.LevelEditorSubsystem)
cam=unreal.get_editor_subsystem(unreal.EditorActorSubsystem).spawn_actor_from_class(unreal.CameraActor,position,rotation)
cam.set_actor_label('ToonOutlineTemporalCamera')
cam.camera_component.set_editor_property('constrain_aspect_ratio',False)
level.editor_set_viewport_realtime(False)
level.editor_request_begin_play()
unreal.EditorPythonScripting.set_keep_python_script_alive(True)
world=pc=cam=None
game_volumes=[]
phase=frame=sample=0
pending=None
busy=finished=False
started=time.monotonic()
def cmd(t): unreal.SystemLibrary.execute_console_command(world,t,pc)
def debug(i): cmd('r.Toon.DeferredVolumes.DebugView '+str(i))
def stable(b):
    for vol in game_volumes: vol.set_stabilize_outlines(b)
def pose(i):
    cam.set_actor_location_and_rotation(position+unreal.Vector(i*.6,i*.3,0),unreal.Rotator(pitch=rotation.pitch,yaw=rotation.yaw+i*.08,roll=rotation.roll),False,True)
def width(w):
    for vol in game_volumes: vol.set_outline_settings(True,unreal.LinearColor(.015,.01,.008,1),w,1,True,True,.02)
phases=[
 ('static-off',8,lambda:(stable(False),debug(120)),False),
 ('static-on',8,lambda:stable(True),False),
 ('history',2,lambda:debug(132),False),
 ('cut',1,lambda:pc.player_camera_manager.set_game_camera_cut_this_frame(),False),
 ('recovered',2,lambda:None,False),
 ('settings-reset',1,lambda:width(3),False),
 ('settings-recovered',2,lambda:None,False),
 ('moving-off',16,lambda:(stable(False),debug(120)),True),
 ('moving-on',16,lambda:stable(True),True),
 ('moving-history',8,lambda:debug(132),True),
 ('tsr-history',2,lambda:(cmd('r.AntiAliasingMethod 4'),cmd('r.ScreenPercentage 67')),False),
 ('tsr-static',8,lambda:debug(120),False),
 ('tsr-moving',16,lambda:None,True),
 ('normal',1,lambda:debug(0),False),
]
if city:
    phases += [(name,1,lambda i=i:debug(i),False) for name,i in [('highlight',125),('texture',126),('material',127),('ao',128),('indirect',129),('reflection',130)]]
def finish(ok,reason):
    global finished
    finished=True
    unreal.log(('OUTLINE_TEMPORAL_PASS: ' if ok else 'OUTLINE_TEMPORAL_FAILED: ')+reason)
    if pc is not None: cmd('Toon.Test.ViewportSize 0 0')
    level.editor_request_end_play();level.editor_set_viewport_realtime(True)
    unreal.unregister_slate_post_tick_callback(handle)
    unreal.EditorPythonScripting.set_keep_python_script_alive(False)
def tick(dt):
    global world,pc,cam,game_volumes,phase,frame,sample,pending,busy
    if busy or finished:return
    busy=True
    try:
        if time.monotonic()-started>600:raise RuntimeError('capture timeout')
        if world is None:
            worlds=unreal.EditorLevelLibrary.get_pie_worlds(False)
            if not worlds:return
            world=worlds[0];pc=unreal.GameplayStatics.get_player_controller(world,0)
            if pc is None:world=None;return
            cam=next(a for a in unreal.GameplayStatics.get_all_actors_of_class(world,unreal.CameraActor) if a.get_actor_label()=='ToonOutlineTemporalCamera')
            game_volumes=[c for a in unreal.GameplayStatics.get_all_actors_of_class(world,unreal.Actor) for c in a.get_components_by_class(unreal.DeferredToonVolumeComponent)]
            pc.set_view_target_with_blend(cam,0)
            for t in ['Toon.Test.ViewportSize 960 540','r.AntiAliasingMethod 0','r.ScreenPercentage 100','ShowFlag.Tonemapper 0','ShowFlag.Bloom 0','ShowFlag.MotionBlur 0','gamma 1','r.EyeAdaptationQuality 0','r.EyeAdaptation.PreExposureOverride 1','t.IdleWhenNotForeground 0']:
                cmd(t)
        if pending is not None:
            if not pending.exists():return
            if struct.unpack('>II',pending.read_bytes()[16:24])!=(960,540):
                pending.rename(pending.with_name('discard-'+str(time.time_ns())+'.png'));pending=None
            else:pending=None;sample+=1
        if phase==len(phases):finish(True,'ordinary frames captured; no assets saved');return
        name,count,action,moving=phases[phase]
        if frame==0:pose(0);action();unreal.log('OUTLINE_TEMPORAL_PHASE: '+name)
        frame+=1
        if frame<(240 if phase==0 else 1 if name in ('cut','settings-reset') else 40):return
        if sample>=count:phase+=1;sample=frame=0;return
        if moving:pose(sample)
        pending=out/(name+'-'+str(sample).zfill(3)+'.png')
        cmd('Shot filename="'+str(pending)+'" -nosuffix')
    except Exception as e:finish(False,str(e))
    finally:busy=False
handle=unreal.register_slate_post_tick_callback(tick)
