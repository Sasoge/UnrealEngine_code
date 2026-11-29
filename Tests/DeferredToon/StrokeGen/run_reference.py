"""Render and verify the isolated eave on D3D12. See the StrokeGen architecture for usage."""

import argparse
from collections import defaultdict
import json
from pathlib import Path

import numpy as np
from PIL import Image
import slangpy as gpu


def mesh_from_obj(path):
    points, triangles = [], []
    for line in path.read_text(encoding="utf-8-sig").splitlines():
        parts = line.split()
        if parts[:1] == ["v"]:
            points.append([float(x) for x in parts[1:4]])
        elif parts[:1] == ["f"]:
            if len(parts) != 4:
                raise ValueError("Export a triangulated UE static mesh")
            face = [int(x.split("/")[0]) for x in parts[1:]]
            if min(face) < 1 or max(face) > len(points):
                raise ValueError("Expected positive OBJ position indices")
            triangles.append(np.array(face) - 1)
    vertices, inverse = np.unique(
        np.asarray(points, np.float32), axis=0, return_inverse=True
    )
    faces = inverse.reshape(-1)[triangles]
    adjacency = defaultdict(list)
    for a, b, c in faces:
        for p, q, opposite in [(a, b, c), (b, c, a), (c, a, b)]:
            adjacency[min(p, q), max(p, q)].append((p, q, opposite))
    edges = []
    stats = dict(open=0, nonmanifold=0, winding=0, concave=0)
    for adj in adjacency.values():
        if len(adj) != 2:
            stats["open" if len(adj) == 1 else "nonmanifold"] += 1
            continue
        (a, b, c), (q, p, d) = adj
        if (a, b) != (p, q):
            stats["winding"] += 1
            continue
        normal = np.cross(vertices[b] - vertices[a], vertices[c] - vertices[a])
        if np.dot(normal, vertices[d] - vertices[a]) > 1e-5 * np.linalg.norm(normal):
            stats["concave"] += 1
            continue
        edges.append((a, b, c, d))
    if not edges:
        raise ValueError("No two-sided contour candidates in mesh")
    return vertices, faces.astype(np.uint32), np.asarray(edges, np.uint32), stats


class Reference:
    def __init__(self, width, height):
        self.w, self.h = width, height
        self.device = gpu.Device(
            type=gpu.DeviceType.d3d12,
            compiler_options={
                "include_paths": [
                    Path(__file__).resolve().parent,
                    Path(__file__).resolve().parents[3]
                    / "Engine/Shaders/Private/DeferredToonStroke",
                ]
            },
        )
        self.kernels = {}

    def buffer(self, elements, components=1, data=None):
        if data is None:
            data = np.zeros((elements, components), np.uint32)
        return self.device.create_buffer(
            struct_size=4 * components,
            data=np.ascontiguousarray(data),
            usage=gpu.BufferUsage.shader_resource | gpu.BufferUsage.unordered_access,
        )

    def stage(self, module, name, count, **params):
        if name not in self.kernels:
            program = self.device.load_program(module, [name])
            self.kernels[name] = self.device.create_compute_kernel(program)
        self.kernels[name].dispatch(thread_count=[count, 1, 1], vars=params)

    def draw(
        self, module, entries, count, params, *, depth=False, points=False, scale=1
    ):
        w, h = self.w * scale, self.h * scale
        tex = self.device.create_texture(
            format=gpu.Format.rgba32_float,
            width=w,
            height=h,
            usage=gpu.TextureUsage.render_target | gpu.TextureUsage.shader_resource,
        )
        clear = [1, 1, 1, 1] if entries[0] == "DepthVS" else [0, 0, 0, 0]
        desc = {
            "color_attachments": [
                {
                    "view": tex.create_view({}),
                    "load_op": gpu.LoadOp.clear,
                    "clear_value": clear,
                }
            ]
        }
        options = {}
        if depth:
            z = self.device.create_texture(
                format=gpu.Format.d32_float,
                width=w,
                height=h,
                usage=gpu.TextureUsage.depth_stencil,
            )
            desc["depth_stencil_attachment"] = {
                "view": z.create_view({}),
                "depth_load_op": gpu.LoadOp.clear,
                "depth_clear_value": 1.0,
            }
            options["depth_stencil"] = {
                "format": gpu.Format.d32_float,
                "depth_test_enable": True,
                "depth_write_enable": True,
                "depth_func": gpu.ComparisonFunc.less_equal,
            }
        pipe = self.device.create_render_pipeline(
            program=self.device.load_program(module, entries),
            input_layout=None,
            primitive_topology=(
                gpu.PrimitiveTopology.point_list
                if points
                else gpu.PrimitiveTopology.triangle_list
            ),
            targets=[{"format": gpu.Format.rgba32_float}],
            rasterizer={"cull_mode": gpu.CullMode.none},
            **options,
        )
        cmd = self.device.create_command_encoder()
        with cmd.begin_render_pass(desc) as render:
            render.set_render_state(
                {
                    "viewports": [gpu.Viewport.from_size(w, h)],
                    "scissor_rects": [gpu.ScissorRect.from_size(w, h)],
                }
            )
            root = gpu.ShaderCursor(render.bind_pipeline(pipe))
            for k, v in params.items():
                setattr(root, k, v)
            if count:
                render.draw({"vertex_count": count})
        self.device.submit_command_buffer(cmd.finish())
        return tex

    def raster(self, vertices, faces, edges, yaw, blocker=False):
        unit = lambda v: v / np.linalg.norm(v)
        target = (vertices.min(0) + vertices.max(0)) / 2
        radius = np.linalg.norm(vertices.max(0) - vertices.min(0)) / 2
        angle = np.deg2rad(yaw)
        forward = unit(np.array([np.sin(angle), 0.24, -np.cos(angle)]))
        right = unit(np.cross(forward, [0, 1, 0]))
        up = np.cross(right, forward)
        eye = target - forward * radius * 3.5
        cam = dict(
            size=[self.w, self.h],
            eye=eye.tolist(),
            focal=0.83 * self.w,
            forwardAxis=forward.tolist(),
            rightAxis=right.tolist(),
            upAxis=up.tolist(),
        )
        # Verified precondition for this isolated fixture's unclipped Bresenham setup.
        delta = vertices - eye
        z = delta @ forward
        extent = np.abs(
            np.stack([delta @ right, delta @ up], axis=1) * cam["focal"] / z[:, None]
        )
        if (
            np.any(z <= 1)
            or np.any(z >= 2000)
            or np.any(extent > np.array([self.w, self.h]) / 2 - 1)
        ):
            raise ValueError(
                "Model crosses the fixture frustum; reframe before rendering"
            )
        verts = self.buffer(len(vertices), 3, vertices)
        index = self.buffer(faces.size, data=faces.reshape(-1))
        depth_vertices = verts
        if blocker:
            center = target - forward * radius * 0.7
            corners = [
                center + right * x + up * y
                for x, y in [(-7, -130), (7, -130), (7, 130), (-7, 130)]
            ]
            depth_vertices = self.buffer(
                len(vertices) + 4, 3, np.vstack([vertices, corners]).astype(np.float32)
            )
            quad = np.array([0, 1, 2, 0, 2, 3], np.uint32) + len(vertices)
            index = self.buffer(
                faces.size + 6, data=np.r_[faces.ravel(), quad].astype(np.uint32)
            )
        model_depth = self.draw(
            "Contour.slang",
            ["DepthVS", "DepthPS"],
            faces.size + 6 * int(blocker),
            dict(**cam, vertices=depth_vertices, indices=index),
            depth=True,
        )
        count = len(edges)
        counts = self.buffer(count)
        projected = self.buffer(count * 2, 4)
        self.stage(
            "Contour.slang",
            "Extract",
            count,
            **cam,
            vertices=verts,
            edges=self.buffer(count, 4, edges),
            edgeCount=count,
            counts=counts,
            projected=projected,
        )
        other = self.buffer(count)
        for bit in range((count - 1).bit_length()):
            self.stage(
                "Contour.slang",
                "ScanCounts",
                count,
                edgeCount=count,
                stride=1 << bit,
                scanIn=counts,
                scanOut=other,
            )
            counts, other = other, counts
        fragment_count = int(counts.to_numpy().view(np.uint32).reshape(-1)[-1])
        return self.draw(
            "Contour.slang",
            ["PixelVS", "PixelPS"],
            fragment_count,
            dict(
                size=cam["size"],
                projected=projected,
                offsets=counts,
                edgeCount=count,
                sceneDepth=model_depth,
            ),
            depth=True,
            points=True,
        )

    def vectorize(self, tex):
        cap = self.w * self.h * 4

        def run(name, **params):
            self.stage("Strokes.slang", name, cap, **params)

        next_edge, prev, heads, bases = [self.buffer(cap) for _ in range(4)]
        total = self.buffer(1)
        a, b = self.buffer(cap, 2), self.buffer(cap, 2)
        run(
            "Link",
            size=[self.w, self.h],
            capacity=cap,
            contour=tex,
            nextEdge=next_edge,
            prevEdge=prev,
            listOut=a,
        )
        for _ in range(cap.bit_length()):
            run("FindHead", size=[self.w, self.h], capacity=cap, listIn=a, listOut=b)
            a, b = b, a
        run(
            "StartRank",
            capacity=cap,
            listIn=a,
            listOut=b,
            nextEdge=next_edge,
            prevEdge=prev,
            heads=heads,
        )
        a, b = b, a
        for _ in range(cap.bit_length()):
            run("Rank", capacity=cap, listIn=a, listOut=b)
            a, b = b, a
        run(
            "Allocate",
            capacity=cap,
            nextEdge=next_edge,
            prevEdge=prev,
            listIn=a,
            heads=heads,
            bases=bases,
            total=total,
        )
        rings = self.buffer(cap, 4)
        pos, tmp = self.buffer(cap, 2), self.buffer(cap, 2)
        run(
            "Serialize",
            capacity=cap,
            size=[self.w, self.h],
            nextEdge=next_edge,
            prevEdge=prev,
            listIn=a,
            heads=heads,
            bases=bases,
            rings=rings,
            positions=pos,
        )
        # Readbacks belong to the diagnostic harness. The algorithms run on the GPU.
        n = int(total.to_numpy().view(np.uint32)[0])
        nxt = next_edge.to_numpy().view(np.uint32).ravel()
        prv = prev.to_numpy().view(np.uint32).ravel()
        ids = np.flatnonzero(nxt != 0xFFFFFFFF)
        assert n == len(ids) and np.array_equal(prv[nxt[ids]], ids)
        records = rings.to_numpy().view(np.uint32).reshape(-1, 4)[:n]
        assert np.array_equal(np.sort(records[:, 3]), ids)
        assert np.array_equal(records[:, 0] + records[:, 1], np.arange(n))
        ordered_next = records[:, 0] + (records[:, 1] + 1) % records[:, 2]
        assert np.array_equal(records[ordered_next, 3], nxt[records[:, 3]])
        for _ in range(2):
            run("Smooth", rings=rings, total=total, inputPos=pos, positions=tmp)
            pos, tmp = tmp, pos
        tan = self.buffer(cap, 2)
        keep, rejected = self.buffer(cap), self.buffer(cap)
        run(
            "FitAndVote",
            size=[self.w, self.h],
            total=total,
            rings=rings,
            inputPos=pos,
            contour=tex,
            tangents=tan,
            keep=keep,
        )
        run("CountRejected", total=total, rings=rings, keep=keep, rejected=rejected)
        arc, aux = self.buffer(cap, 4), self.buffer(cap, 4)
        run(
            "StartArc",
            total=total,
            rings=rings,
            keep=keep,
            rejected=rejected,
            inputPos=pos,
            arcOut=arc,
        )
        for _ in range(max(n, 1).bit_length()):
            run("ScanArc", total=total, arcIn=arc, arcOut=aux)
            arc, aux = aux, arc
        distances = arc.to_numpy().view(np.float32).reshape(-1, 4)[:n, :2]
        visible = keep.to_numpy().view(np.uint32).ravel()[:n].astype(bool)
        starts = arc.to_numpy().view(np.uint32).reshape(-1, 4)[:n, 2]
        assert np.all(starts >= 0x80000000)
        ids = starts & 0x7FFFFFFF
        assert np.all(distances[ids, 0] == 0)
        assert np.all(records[ids, 0] == records[:, 0])
        assert np.isfinite(distances).all() and np.all(distances >= 0)
        same = visible & visible[ordered_next] & (distances[ordered_next, 0] > 0)
        assert np.allclose(
            distances[same].sum(1),
            distances[ordered_next[same]].sum(1),
            rtol=5e-5,
            atol=1e-4,
        )
        inputs = dict(
            size=[self.w, self.h],
            total=total,
            rings=rings,
            keep=keep,
            rejected=rejected,
            tangents=tan,
            inputPos=pos,
            arcIn=arc,
        )
        return (
            inputs,
            records.copy(),
            int(np.count_nonzero(visible & (distances[:, 0] == 0))),
        )

    def check_topology(self):
        # All 16 local occupancy patterns, plus a hole, diagonal saddle,
        # viewport border and a T junction. Guard bands isolate each example.
        mask = np.zeros((self.h, self.w, 4), np.float32)
        expected_loops = 0
        for bits in range(16):
            for k in range(4):
                if bits & (1 << k):
                    mask[4 + k // 2, 4 * bits + k % 2, :3] = [1, 0, 1]
            expected_loops += int(bits != 0)
        mask[16:21, 0:5, :3] = [1, 0, 1]
        mask[17:20, 1:4] = 0
        mask[16, 9:14, :3] = [1, 0, 1]
        mask[16:21, 11, :3] = [1, 0, 1]
        tex = self.device.create_texture(
            format=gpu.Format.rgba32_float,
            width=self.w,
            height=self.h,
            usage=gpu.TextureUsage.shader_resource,
            data=mask,
        )
        _, records, _ = self.vectorize(tex)
        assert np.count_nonzero(records[:, 1] == 0) == expected_loops + 3
        assert np.all(mask[:, :, 2].ravel()[records[:, 3] // 4] > 0)
        return len(records)

    def fixture(self, vertices, faces, edges, yaw, output):
        contour = self.raster(vertices, faces, edges, yaw)
        inputs, records, strokes = self.vectorize(contour)
        coverages = []
        for taper, label in [(0, "uniform"), (8, "taper")]:
            brush = self.draw(
                "Strokes.slang",
                ["BrushVS", "BrushPS"],
                6 * len(records),
                dict(**inputs, fullWidth=3.0, taper=taper),
                scale=3,
            )
            image = brush.to_numpy()
            coverage = image[:, :, 3].reshape(self.h, 3, self.w, 3).mean((1, 3))
            coverages.append(coverage)
            Image.fromarray(np.uint8(255 * (1 - coverage))).save(
                output / f"{label}.png"
            )
            if taper:
                Image.fromarray(np.uint8(image[:, :, :3] * 255)).resize(
                    (self.w, self.h), Image.Resampling.BOX
                ).save(output / "arc.png")
        assert coverages[1].sum() > 0 and coverages[0].sum() > coverages[1].sum()
        data = contour.to_numpy()
        Image.fromarray(
            np.uint8(np.clip(data[:, :, :3] * 0.5 + 0.5, 0, 1) * 255)
            * (data[:, :, 2:3] > 0)
        ).save(output / "direction.png")
        return dict(
            yaw=yaw,
            contour_pixels=int(np.count_nonzero(data[:, :, 2])),
            pixel_edges=len(records),
            rings=int(np.count_nonzero(records[:, 1] == 0)),
            strokes=strokes,
            uniform_coverage=float(coverages[0].sum()),
            taper_coverage=float(coverages[1].sum()),
        )


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("mesh", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    vertices, faces, edges, stats = mesh_from_obj(args.mesh)
    ref = Reference(384, 192)
    test_edges = ref.check_topology()
    frames = []
    for yaw in [14, 16, 18]:
        output = args.output / f"yaw{yaw}"
        output.mkdir(parents=True, exist_ok=True)
        frames.append(ref.fixture(vertices, faces, edges, yaw, output))
    blocked = ref.raster(vertices, faces, edges, 16, blocker=True)
    raw = blocked.to_numpy()[:, :, 2]
    mid = ref.w // 2
    assert np.any(raw) and not np.any(raw[:, mid - 2 : mid + 2])
    assert 0 < np.count_nonzero(raw) < frames[1]["contour_pixels"]
    _, _, split = ref.vectorize(blocked)
    Image.fromarray(np.uint8(raw * 255)).save(args.output / "occluded.png")
    report = dict(
        topology_fixture_edges=test_edges,
        occluded_contour_pixels=int(np.count_nonzero(raw)),
        occluded_strokes=split,
        adapter=ref.device.info.adapter_name,
        vertices=len(vertices),
        triangles=len(faces),
        candidate_edges=len(edges),
        excluded=stats,
        frames=frames,
    )
    print(json.dumps(report, indent=2))
    (args.output / "result.json").write_text(
        json.dumps(report, indent=2), encoding="utf-8"
    )


if __name__ == "__main__":
    main()
