"""Visible region selection must precede MaxVisible truncation.

Ordinary offscreen PIE frames in the existing unsaved fixture. Eight higher-
priority offscreen/zero-weight regions must not evict the one visible region.
No user assets are saved and no Computer Use is required.
"""
from pathlib import Path
base = Path(__file__).with_name('verify_volume_batch_editor.py')
exec(compile(base.read_text(encoding='utf-8-sig'), str(base), 'exec'), globals())
out = Path(unreal.Paths.project_saved_dir()) / ('Automation/ToonVisibility-' + time.strftime('%H%M%S'))
out.mkdir(parents=True, exist_ok=True)
unreal.log('VOLUME_VISIBILITY_OUTPUT: ' + str(out))

def selection(blockers, cap, cull=1):
    configure(9, 1)
    ordered = sorted(game_volumes, key=lambda c: c.get_path_name())
    for i, c in enumerate(ordered):
        c.set_enabled(i == 0 or blockers)
        c.set_priority(-100 if i == 0 else 100 + i)
        c.set_world_location(unreal.Vector(0, 0, 0) if i % 2 == 0 else unreal.Vector(10000000, 10000000, 10000000), False, False)
        c.set_box_extent(unreal.Vector(4000, 4000, 4000) if i == 0 else unreal.Vector(100, 100, 100))
        c.set_blend_weight(1 if i == 0 or i % 2 else 0)
        c.set_edge_falloff(0)
        c.set_outline_settings(False, unreal.LinearColor(0, 0, 0, 1), 2, 1, True, True, .02)
    cmd('r.Toon.DeferredVolumes.MaxVisible ' + str(cap))
    cmd('r.Toon.DeferredVolumes.CullVolumes ' + str(cull))

def no_visible_region():
    selection(True, 1)
    for c in game_volumes: c.set_blend_weight(0)

phases = [
    ('baseline-cap1', 1, lambda: selection(False, 1), False),
    ('blockers-cap1', 1, lambda: selection(True, 1), False),
    ('blockers-cap16', 1, lambda: selection(True, 16), False),
    ('unculled-cap1', 1, lambda: selection(True, 1, 0), False),
    ('none-visible', 1, no_visible_region, False),
]
