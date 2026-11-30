"""Run inside Blender on art/field-lights.blend. Export original geometry and packed labels."""
import bpy
import json
from pathlib import Path

out = Path(__file__).resolve().parents[1] / "build" / "art"
out.mkdir(parents=True, exist_ok=True)
deps = bpy.context.evaluated_depsgraph_get()
for name, prefix in [('Torch','CD4'), ('Flare','R3')]:
    root = bpy.data.objects[prefix+'_Root']
    parts = []
    for obj in root.children:
        if obj.type != 'MESH':
            continue
        evaluated = obj.evaluated_get(deps)
        mesh = evaluated.to_mesh()
        mesh.calc_loop_triangles()
        rel = root.matrix_world.inverted() @ obj.matrix_world
        normal_matrix = rel.to_3x3().inverted().transposed()
        mat = mesh.materials[0]
        shader = mat.node_tree.nodes.get('Principled BSDF')
        image = next((n.image for n in mat.node_tree.nodes if n.type=='TEX_IMAGE'), None)
        if image:
            (out/(name+'.png')).write_bytes(image.packed_file.data)
        vertices, faces, keys = [], [], {}
        for tri in mesh.loop_triangles:
            face = []
            for idx in tri.loops:
                loop = mesh.loops[idx]
                pos = rel @ mesh.vertices[loop.vertex_index].co
                normal = (normal_matrix @ mesh.corner_normals[idx].vector).normalized()
                uv = mesh.uv_layers.active.data[idx].uv if mesh.uv_layers.active else (.5,.5)
                # Positive Y is forward. Use a proper rotation and preserve triangle winding.
                point = (pos.y*70,pos.z*70,pos.x*70,normal.y,normal.z,normal.x,uv[0],1-uv[1])
                key = tuple(round(v,6) for v in point)
                if key not in keys:
                    keys[key]=len(vertices)
                    vertices.append(key)
                face.append(keys[key])
            if len(set(face))==3:
                faces.append(face)
        color = shader.inputs['Base Color'].default_value[:3]
        parts.append(dict(name=obj.name, material=mat.name, texture=bool(image),
                          color=list(color), vertices=vertices, faces=faces))
        evaluated.to_mesh_clear()
    (out/(name+'.json')).write_text(json.dumps(parts,separators=(',',':')))
