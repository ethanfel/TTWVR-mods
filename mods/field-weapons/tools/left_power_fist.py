# SPDX-License-Identifier: GPL-3.0-only
"""Build both wearable gloves from the installed glove and its rigid weapon attachment."""
import argparse
from pathlib import Path
import time

import numpy as np

if not hasattr(time, "clock"):
    time.clock = time.perf_counter
from pyffi.formats.nif import NifFormat as N


def read(path):
    data = N.Data()
    with path.open("rb") as stream:
        data.read(stream)
    return data


def write(data, path):
    with path.open("wb") as stream:
        data.write(stream)


def mat(block, relative_to):
    return np.array(block.get_transform(relative_to).as_list())


def set_matrix(node, matrix):
    transform = N.Matrix44()
    for i, row in enumerate(matrix, 1):
        for j, value in enumerate(row, 1):
            setattr(transform, f"m_{i}{j}", value)
    node.set_transform(transform)


def transform_surface(shape, transform):
    data = shape.data
    for vectors, directions in ((data.vertices, False), (data.normals, True)):
        for v in vectors:
            xyz = np.array([v.x, v.y, v.z]) @ transform[:3, :3]
            v.x, v.y, v.z = xyz if directions else xyz + transform[3, :3]
    triangles = list(data.get_triangles())
    if np.linalg.det(transform[:3, :3]) < 0:
        triangles = [(a, c, b) for a, b, c in triangles]
    data.set_triangles(triangles)
    data.update_center_radius()
    if data.has_normals and data.num_uv_sets:
        shape.update_tangent_space()
    return triangles


def generate(meshes, output, side):
    left_hand = side == "Left"
    partition_id = 3 if left_hand else 4
    def destination(name):
        return name.replace(b"Bip01 R ", b"Bip01 L ") if left_hand else name
    directory = meshes / "weapons/hand2hand"
    glove = read(directory / "powerfist.nif")
    rigid = read(directory / "powerfistrigid.nif").roots[0]
    skeleton = read(meshes / "characters/_male/skeleton.nif").roots[0]
    root = glove.roots[0]
    basis = {n.name: mat(n, skeleton) for n in skeleton.tree() if isinstance(n, N.NiNode)}
    reflection = np.diag([-1., 1., 1., 1.]) if left_hand else np.eye(4)
    bones = {}
    skin_shape, = [g for g in root.children if isinstance(g, N.NiGeometry)]
    for bone in skin_shape.skin_instance.bones:
        right = bone.name
        left = destination(right)
        assert bone in root.children
        local_mirror = basis[right] @ reflection @ np.linalg.inv(basis[left])
        # These exported bones use the glove's bind pose, which can differ from the skeleton.
        set_matrix(bone, np.linalg.inv(local_mirror) @ mat(bone, root) @ reflection)
        bone.name = left
        bones[left] = bone
    triangles = transform_surface(skin_shape, reflection)
    skin_shape.name = b"FW Left Power Fist Glove"
    skin_shape.update_bind_position()
    skin_shape.update_skin_center_radius()
    skin_shape.update_skin_partition(maxbonesperpartition=18, stripify=False,
                                     triangles=triangles, trianglepartmap=[partition_id] * len(triangles))
    # The weapon NIF declares its two actual attachment frames with @ markers.
    # Convert each visible surface from its marker into the matching left bone's bind pose.
    for marker in rigid.children:
        if not isinstance(marker, N.NiNode) or not marker.name.startswith(b"@Bip01 R "):
            continue
        right = marker.name[1:]
        left = destination(right)
        if left not in bones:
            bone = N.NiNode()
            bone.name = left
            set_matrix(bone, basis[left])
            root.add_child(bone)
            bones[left] = bone
        bone = bones[left]
        mirror = basis[right] @ reflection @ np.linalg.inv(basis[left])
        for original in marker.tree():
            if not isinstance(original, N.NiTriBasedGeom) or original.flags & 1:
                continue
            geom = original.get_interchangeable_tri_shape()
            geom.name = b"FW Left " + original.name
            geom.controller = None
            set_matrix(geom, np.eye(4))
            root.add_child(geom)
            triangles = transform_surface(geom, mat(original, marker) @ mirror @ mat(bone, root))
            geom.skin_instance = N.BSDismemberSkinInstance()
            geom.skin_instance.skeleton_root = root
            geom.skin_instance.data = N.NiSkinData()
            geom.add_bone(bone, dict.fromkeys(range(geom.data.num_vertices), 1.))
            geom.update_bind_position()
            geom.update_skin_center_radius()
            geom.update_skin_partition(maxbonesperpartition=18, stripify=False,
                                      triangles=triangles, trianglepartmap=[partition_id] * len(triangles))
            for partition in geom.skin_instance.partitions:
                partition.part_flag.pf_editor_visible = 1
                partition.part_flag.pf_start_net_boneset = 1
            for prop in geom.get_properties():
                if isinstance(prop, N.BSShaderPPLightingProperty):
                    prop.shader_flags.sf_skinned = 1
    # Match the native multi-surface left glove. Fallout groups consecutive
    # shapes with the same name and numbered suffix into one biped slot node.
    surfaces = [g for g in root.children if isinstance(g, N.NiGeometry)]
    assert len(surfaces) > 3
    for i, shape in enumerate(surfaces):
        shape.name = f"FW {side} Power Fist:{i}".encode()
    root.set_children(surfaces + [n for n in root.children if n not in surfaces])
    output.mkdir(parents=True, exist_ok=True)
    write(glove, output / f"{side.lower()}-power-fist.nif")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("meshes", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    for side in ("Left", "Right"):
        generate(args.meshes, args.output, side)
