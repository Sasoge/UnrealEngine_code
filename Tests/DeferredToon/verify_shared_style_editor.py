"""Shared-profile rendering parity and live propagation on registered PIE volumes.
Uses the existing unsaved fixture; no user assets/levels saved or Computer Use.
"""
from pathlib import Path
base = Path(__file__).with_name('verify_volume_batch_editor.py')
exec(compile(base.read_text(encoding='utf-8-sig'), str(base), 'exec'), globals())
out = Path(unreal.Paths.project_saved_dir()) / ('Automation/ToonSharedStyle-' + time.strftime('%H%M%S'))
out.mkdir(parents=True, exist_ok=True)
unreal.log('SHARED_STYLE_OUTPUT: ' + str(out))
profile = None
active = []
def local_baseline():
    global profile, active
    configure(4,1)
    active = sorted(game_volumes,key=lambda c:c.get_path_name())[:4]
    profile = unreal.new_object(unreal.DeferredToonShadingProfile)
    profile.copy_from_volume(active[0])
    for c in active:
        c.set_shared_shading_profile(profile)
        c.make_shading_local()
def shared():
    for c in active: c.set_shared_shading_profile(profile)
def edit_shared():
    profile.set_editor_property('base_color_weight', 1.0)
    profile.set_editor_property('outline_color', unreal.LinearColor(1,0,0,1))
    profile.set_editor_property('enable_outline', True)
    profile.set_editor_property('other_lighting_weight', 0.0)
def detached():
    for c in active: c.make_shading_local()
phases = [
    ('local',1,local_baseline,False),
    ('shared',1,shared,False),
    ('shared-edit',1,edit_shared,False),
    ('detached',1,detached,False),
]
