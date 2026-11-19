"""Region union, priority, world-frame and overlay compatibility in ordinary PIE.
Run with -d3d12 -sm6, then -d3d11 -sm5. No assets are saved.
"""
from pathlib import Path
base = Path(__file__).with_name('verify_volume_batch_editor.py')
exec(compile(base.read_text(encoding='utf-8-sig'), str(base), 'exec'), globals())
out = Path(unreal.Paths.project_saved_dir()) / ('Automation/ToonRegions-' + platform + '-' + time.strftime('%H%M%S'))
out.mkdir(parents=True, exist_ok=True)
unreal.log('REGION_OUTPUT: ' + str(out))
profiles = []

def init_profiles():
    if profiles: return
    for color in ((.12, .27, .6), (.6, .12, .08)):
        p = unreal.new_object(unreal.DeferredToonShadingProfile)
        p.set_editor_property('output_mode', unreal.DeferredToonVolumeOutputMode.TOON_RECOMPOSE)
        p.set_editor_property('base_color_weight', 0.)
        p.set_editor_property('use_light_bands', True)
        b = unreal.DeferredToonLightBand()
        b.set_editor_property('min_response', 0.)
        b.set_editor_property('value', 0.)
        b.set_editor_property('override_color', True)
        b.set_editor_property('color', unreal.LinearColor(*color, 1))
        b.set_editor_property('shadow_mapping_weight', 1.)
        # Production palettes require at least two entries. Keep their colors
        # identical so the priority test isolates ownership from lighting.
        p.set_editor_property('light_bands', [b, b])
        p.set_editor_property('shadow_texture', unreal.load_asset('/Engine/EngineResources/DefaultTexture'))
        p.set_editor_property('shadow_texture_weight', 0.)
        p.set_editor_property('shadow_texture_variation', 0.)
        p.set_editor_property('region_texture_size', unreal.Vector(450, 700, 550))
        p.set_editor_property('region_texture_origin', unreal.Vector(31, 73, 19))
        p.set_editor_property('region_texture_rotation', unreal.Rotator(0, 27, 0))
        p.set_editor_property('enable_outline', True)
        p.set_editor_property('stabilize_outlines', False)
        p.set_editor_property('additional_outline_sources', 2)
        p.set_editor_property('outline_color', unreal.LinearColor(0, 0, 0, 1))
        profiles.append(p)

def setup(count=1, texture=False, split=False, batch=1, overlay=False):
    init_profiles()
    configure(count, batch)
    profiles[0].set_editor_property('shadow_texture_weight', 1. if texture else 0.)
    profiles[0].set_editor_property('enable_outline', not overlay)
    for i, c in enumerate(sorted(game_volumes, key=lambda c:c.get_path_name())):
        c.set_shared_shading_profile(profiles[0])
        c.set_composition(unreal.DeferredToonVolumeComposition.ORDERED_OVERLAY if overlay else unreal.DeferredToonVolumeComposition.REGION)
        c.set_priority(-i)
        c.set_blend_weight(.5)
        c.set_edge_falloff(0.)
        c.set_world_location(unreal.Vector(0, 0, 0), False, False)
        c.set_world_rotation(unreal.Rotator(0, 0, 0), False, False)
        c.set_world_scale3d(unreal.Vector(1, 1, 1))
        c.set_box_extent(unreal.Vector(4000, 4000, 4000))
        if split and i < count:
            c.set_world_location(unreal.Vector(-1800 if i % 2 == 0 else 1800, 0, 0), False, False)
            c.set_box_extent(unreal.Vector(2200, 4000, 4000))
            c.set_world_rotation(unreal.Rotator(0, 7 if i % 2 == 0 else -11, 0), False, False)

def unequal_weights():
    setup(4)
    for i,c in enumerate(sorted(game_volumes, key=lambda c:c.get_path_name())[:4]):
        c.set_blend_weight((.1, .2, .5, .3)[i])

def priority(red_wins):
    setup(2)
    a,b = sorted(game_volumes, key=lambda c:c.get_path_name())[:2]
    b.set_shared_shading_profile(profiles[1])
    b.set_priority(1 if red_wins else -1)

def red_reference():
    setup(1)
    sorted(game_volumes, key=lambda c:c.get_path_name())[0].set_shared_shading_profile(profiles[1])

def overlay_reference():
    setup(1,overlay=True)
    a = sorted(game_volumes, key=lambda c:c.get_path_name())[0]
    a.set_composition(unreal.DeferredToonVolumeComposition.ORDERED_OVERLAY)
    a.set_blend_weight(.75)

def touching():
    setup(2, texture=True)
    for i,c in enumerate(sorted(game_volumes, key=lambda c:c.get_path_name())[:2]):
        c.set_world_location(unreal.Vector(-2000 if i == 0 else 2000, 0, 0), False, False)
        c.set_box_extent(unreal.Vector(2000, 4000, 4000))

def feather(overlay):
    setup(1,overlay=overlay)
    profiles[0].set_editor_property('enable_outline',False)
    c=sorted(game_volumes,key=lambda c:c.get_path_name())[0]
    c.set_box_extent(unreal.Vector(350, 450, 400))
    c.set_edge_falloff(.4)

def mixed():
    setup(3)
    a,b,c = sorted(game_volumes, key=lambda c:c.get_path_name())[:3]
    a.set_composition(unreal.DeferredToonVolumeComposition.ORDERED_OVERLAY)
    a.set_shared_shading_profile(profiles[1])

def mixed_reference():
    mixed()
    sorted(game_volumes, key=lambda c:c.get_path_name())[2].set_enabled(False)

phases = [
    ('single',1,lambda:setup(),False),
    ('duplicates',1,lambda:setup(4),False),
    ('unequal-weights',1,unequal_weights,False),
    ('split',1,lambda:setup(4,split=True),False),
    ('texture-single',1,lambda:setup(texture=True),False),
    ('texture-split',1,lambda:setup(4,texture=True,split=True),False),
    ('texture-touching',1,touching,False),
    ('priority-blue',1,lambda:priority(False),False),
    ('priority-red',1,lambda:priority(True),False),
    ('red-reference',1,red_reference,False),
    ('priority-red-unbatched',1,lambda:(priority(True),cmd('r.Toon.DeferredVolumes.BatchVolumes 0')),False),
    ('overlay-two',1,lambda:setup(2,overlay=True),False),
    ('overlay-reference',1,overlay_reference,False),
    ('mixed-duplicates',1,mixed,False),
    ('mixed-reference',1,mixed_reference,False),
    ('feather-region',1,lambda:feather(False),False),
    ('feather-overlay',1,lambda:feather(True),False),
]

def hard_overlap(count, front=0):
    setup(count)
    for i, c in enumerate(sorted(game_volumes, key=lambda c:c.get_path_name())[:count]):
        c.set_blend_weight(1.)
        c.set_shared_shading_profile(profiles[i if count == 2 else front])
        profiles[i if count == 2 else front].set_editor_property('enable_outline', False)
        profiles[i if count == 2 else front].notify_shading_changed()
        c.set_priority(10 if i == front else 0)
        if count == 2:
            c.set_world_location(unreal.Vector(-1800 if i == 0 else 1800, 0, 0), False, False)
            c.set_box_extent(unreal.Vector(2000, 4000, 4000))

if '-regionseam' in unreal.SystemLibrary.get_command_line().lower():
    phases = [
        ('seam-blue', 1, lambda:hard_overlap(1, 0), False),
        ('seam-red', 1, lambda:hard_overlap(1, 1), False),
        ('seam-blue-front', 1, lambda:hard_overlap(2, 0), False),
        ('seam-red-front', 1, lambda:hard_overlap(2, 1), False),
    ]

if '-regiontsr' in unreal.SystemLibrary.get_command_line().lower():
    def tsr_setup(touch):
        if touch: touching()
        else: setup(texture=True)
        profiles[0].set_editor_property('stabilize_outlines', True)
        cmd('r.AntiAliasingMethod 4')
        cmd('r.ScreenPercentage 67')
        cmd('ShowFlag.Tonemapper 1')
    phases = [
        ('tsr-single',1,lambda:tsr_setup(False),False),
        ('tsr-moving-single',8,lambda:None,True),
        ('tsr-touching',1,lambda:tsr_setup(True),False),
        ('tsr-moving-touching',8,lambda:None,True),
    ]
