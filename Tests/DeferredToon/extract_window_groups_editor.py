"""Run on Level_Day_Kogecha with -EnablePlugins=GeometryScripting and -ExecutePythonScript. Export a reviewable
+Window list to Saved/Automation. Never modify assets or live config here.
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
    rects = set()
    for i in range(dynamic.get_triangle_count()):
        slot = next(a for a in dynamic.get_triangle_material_id(i) if type(a) == int)
        if slot not in slots:
            continue
        v = [p for p in dynamic.get_triangle_positions(i) if isinstance(p, u.Vector)]
        if len(v) != 3:
            continue
        normal = (v[1] - v[0]).cross(v[2] - v[0])
        axis = 0 if abs(normal.x) > abs(normal.y) else 1
        n = (normal.x, normal.y)[axis]
        bounds = [sorted(round(getattr(p, a), 2) for p in v) for a in 'xyz']
        z, x, y = bounds[2], bounds[1 - axis], bounds[axis]
        # Exclude sloping glass, small accents and shop doors in whole-building meshes.
        if abs(n) < 600 or y[2] - y[0] > 0.5 or ('Window' not in mesh.get_name() and z[0] < 300):
            continue
        # UE source triangles wind clockwise.
        rects.add((('+' if n < 0 else '-') + 'XY'[axis], y[0], x[0], x[2], z[0], z[2]))
    return sorted(rects)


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


lines = []
for path, (asset, glass) in sorted(assets.items()):
    for group in groups(panes(asset, glass)):
        lines.append(f'+Window={path} {group}')
output = Path(u.Paths.project_saved_dir()).resolve() / 'Automation' / 'ToonWindowGroups.ini'
output.parent.mkdir(parents=True, exist_ok=True)
output.write_text('\n'.join(lines) + '\n', encoding='utf-8')
u.log(f'WINDOW_GROUPS {len(lines)} from {len(assets)} meshes in {output}')
