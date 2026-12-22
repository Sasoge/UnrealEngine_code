"""Run on Level_Day_Kogecha with -EnablePlugins=GeometryScripting and -ExecutePythonScript. Export reviewable
+Window lists to Saved/Automation. Review grilles separately, especially
openings already covered by a window group. Never modify assets or live config here.
"""
from pathlib import Path
import unreal as u

world = u.get_editor_subsystem(u.UnrealEditorSubsystem).get_editor_world()
assert world.get_name() == 'Level_Day_Kogecha'
assets = {}
for actor in u.get_editor_subsystem(u.EditorActorSubsystem).get_all_level_actors():
    for component in actor.get_components_by_class(u.StaticMeshComponent):
        mesh = component.get_editor_property('static_mesh')
        if not mesh or not mesh.get_name().startswith(('SM_Window_', 'SM_Building_')):
            continue
        slots = tuple(i for i, mat in enumerate(component.get_materials())
                      if mat and 'glass' in mat.get_name().lower())
        if slots:
            assets.setdefault(mesh.get_path_name(), (mesh, slots))

lod = u.GeometryScriptMeshReadLOD()
lod.lod_type = u.GeometryScriptLODType.SOURCE_MODEL
options = u.GeometryScriptCopyMeshFromAssetOptions()


def panes(mesh, slots):
    dynamic = u.DynamicMesh()
    _, result = u.GeometryScript_AssetUtils.copy_mesh_from_static_mesh_v2(mesh, dynamic, options, lod, False)
    if result != u.GeometryScriptOutcomePins.SUCCESS:
        raise ValueError(mesh.get_path_name())
    rects, backings, strips = set(), set(), []
    for i in range(dynamic.get_triangle_count()):
        slot = next(a for a in dynamic.get_triangle_material_id(i) if type(a) == int)
        v = [p for p in dynamic.get_triangle_positions(i) if isinstance(p, u.Vector)]
        if len(v) != 3:
            continue
        if slot not in slots:
            # Long, thin faces only. Keep bevel and edge triangles as well
            # as the front face so the union measures the full slat width.
            box = tuple((min(a), max(a)) for a in zip(*[(p.x, p.y, p.z) for p in v]))
            dims = sorted(hi-lo for lo, hi in box)
            if dims[2] >= 30 and dims[1] <= 15:
                strips.append(box)
            continue
        normal = (v[1] - v[0]).cross(v[2] - v[0])
        axis = 0 if abs(normal.x) > abs(normal.y) else 1
        n = (normal.x, normal.y)[axis]
        bounds = [sorted(round(getattr(p, a), 2) for p in v) for a in 'xyz']
        z, x, y = bounds[2], bounds[1 - axis], bounds[axis]
        if abs(n) < 600 or y[2] - y[0] > 0.5:
            continue
        # UE source triangles wind clockwise. Ground-floor glass can support
        # a grille without turning an ordinary shop entrance into a window.
        rect = (('+' if n < 0 else '-') + 'XY'[axis], y[0], x[0], x[2], z[0], z[2])
        backings.add(rect)
        if 'Window' in mesh.get_name() or z[0] >= 300:
            rects.add(rect)
    return sorted(rects), sorted(backings), strips


def grille(rect, strips, axis):
    """Look for a regular run immediately in front of one rectangular pane."""
    normal, depth, left, right, bottom, top = rect
    n = 'XY'.index(normal[1])
    sign = 1 if normal[0] == '+' else -1
    u, v = 1-n, 2
    lo, hi, start, end = left, right, bottom, top
    if axis == 'V':
        u, v = v, u
        lo, hi, start, end = bottom, top, left, right
    pieces = []
    for box in strips:
        a, b = box[u]
        low, high = box[v]
        relief = max((d-depth)*sign for d in box[n])
        if not (lo < a <= b < hi and 0.5 <= relief <= 15):
            continue
        if max(abs(start-low), abs(end-high)) > 0.08*(end-start):
            continue
        pieces.append((a, b, relief))
    bars = []
    for a, b, relief in sorted(pieces):
        if bars and a <= bars[-1][1] + 0.05:
            x, y, z = bars[-1]
            bars[-1] = (x, max(y, b), max(z, relief))
        else:
            bars.append((a, b, relief))
    # Narrow frame bevels just inside the opening can look like extra bars.
    # Only trim edge pieces. Never bridge a gap inside the repeated run.
    margin = 0.03 * (hi - lo)
    bars = [bar for bar in bars if lo + margin < (bar[0]+bar[1])/2 < hi - margin]
    count = len(bars)
    if not 4 <= count <= 256:
        return
    centers = [(a+b)/2 for a, b, _ in bars]
    pitch = (centers[-1]-centers[0]) / (count-1)
    width = sum(b-a for a,b,_ in bars) / count
    relief = sum(z for _,_,z in bars) / count
    if not 0.05*pitch < width < 0.85*pitch or count*pitch < 0.60*(hi-lo):
        return
    if any(abs(y-x-pitch) > 0.06*pitch for x,y in zip(centers, centers[1:])):
        return
    if any(abs(b-a-width) > 0.15*width or abs(z-relief) > 0.5 for a,b,z in bars):
        return
    along = (left+right)/2
    x, y = (depth, along) if n == 0 else (along, depth)
    return (f'{normal} {x:.2f} {y:.2f} {(bottom+top)/2:.2f} {(right-left)/2:.2f} '
            f'{(top-bottom)/2:.2f} {count} {axis} {pitch:.2f} {width:.2f} {relief:.2f}')


def adjacent(a, b):
    if a[0] != b[0] or abs(a[1] - b[1]) > 10:
        return False
    dx = max(a[2], b[2]) - min(a[3], b[3])
    dz = max(a[4], b[4]) - min(a[5], b[5])
    return max(dx, dz) <= 20 and min(dx, dz) < -12


def groups(rects):
    while rects:
        group = [rects.pop()]
        for member in group:
            for item in rects[:]:
                if adjacent(member, item):
                    group.append(item)
                    rects.remove(item)
        if len(group) < 2:
            continue
        axis, plane, left, right, bottom, top = zip(*group)
        w, h = max(right) - min(left), max(top) - min(bottom)
        area = sum((r[3] - r[2]) * (r[5] - r[4]) for r in group)
        if area < 0.55 * w * h or max(plane) - min(plane) > 12:
            continue
        depth = (max(plane) + min(plane)) / 2
        along, z = min(left) + w/2, min(bottom) + h/2
        x, y = (along, depth) if axis[0].endswith('Y') else (depth, along)
        yield f'{axis[0]} {x:.2f} {y:.2f} {z:.2f} {w/2:.2f} {h/2:.2f} {len(group)}'


lines, candidates = [], []
for path, (asset, glass) in sorted(assets.items()):
    windows, backings, strips = panes(asset, glass)
    for rect in backings:
        for axis in ('U', 'V'):
            screen = grille(rect, strips, axis)
            if screen:
                candidates.append(f'+Window={path} {screen}')
    for group in groups(windows):
        lines.append(f'+Window={path} {group}')
output = Path(u.Paths.project_saved_dir()).resolve() / 'Automation' / 'ToonWindowGroups.ini'
output.parent.mkdir(parents=True, exist_ok=True)
output.write_text('\n'.join(lines) + '\n', encoding='utf-8')
u.log(f'WINDOW_GROUPS {len(lines)} from {len(assets)} meshes in {output}')
output = output.with_name('ToonGrilles.ini')
output.write_text(''.join(line + '\n' for line in candidates), encoding='utf-8')
u.log(f'GRILLE_CANDIDATES {len(candidates)} in {output}')
