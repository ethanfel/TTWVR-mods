"""Write optical test fixtures into the private lab mod only."""
import math
from pathlib import Path
import sys
import time

if not hasattr(time, "clock"):
    time.clock = time.perf_counter
from pyffi.formats.nif import NifFormat as N

folder = Path(sys.argv[1])

def load(name):
    data = N.Data()
    with (folder / name).open("rb") as file:
        data.read(file)
    return data

def store(data, name):
    with (folder / name).open("wb") as file:
        data.write(file)

def root(data):
    node = data.roots[0]
    node.collision_object = None
    node.controller = None
    node.set_children([])
    return node

# The positive control and the actual NiSpotLight travel through the same NIF loader.
data = load("Flare.nif")
model = root(data)
for typ, label, x, color in [(N.NiPointLight, b"FLControlPoint", -12, (0, 1, 0)),
                             (N.NiSpotLight, b"FLExplicitSpot", 12, (1, 0, 0))]:
    light = typ()
    light.name = label
    light.flags = 14
    light.translation.x = x
    light.dimmer = 3.8
    light.diffuse_color.r, light.diffuse_color.g, light.diffuse_color.b = color
    light.switch_state = True
    light.constant_attenuation = 1
    light.linear_attenuation = 0.001
    if isinstance(light, N.NiSpotLight):
        light.cutoff_angle = 18
        light.unknown_float = 10
        light.exponent = 2
    model.add_child(light)
    model.add_effect(light)
store(data, "Flare.nif")

# A matte sleeve with a closed back. Both sides have real triangles so the
# result is independent of which faces the renderer culls for shadow rays.
data = load("Torch.nif")
shape = next(s for s in data.blocks if isinstance(s, N.NiTriShape) and s.name == b"Chipped service enamel")
model = root(data)
shape.name = b"FLOpticalSleeve"
shape.translation.x = shape.translation.y = shape.translation.z = 0
d = N.NiTriShapeData()
shape.data = d
vertices, normals, faces = [], [], []
segments = 32
for inside in (False, True):
    start = len(vertices)
    for y in (-6.0, 16.0):
        for j in range(segments):
            a = math.tau * j / segments
            x, z = math.cos(a), math.sin(a)
            vertices.append((5.0*x, y, 5.0*z))
            sign = -1 if inside else 1
            normals.append((x*sign, 0, z*sign))
    for j in range(segments):
        a, b = start+j, start+(j+1)%segments
        for tri in [(a,a+segments,b), (b,a+segments,b+segments)]:
            faces.append(tri[::-1] if inside else tri)
    for j in range(1,segments-1):
        tri = (start,start+j,start+j+1)
        faces.append(tri[::-1] if inside else tri)
d.num_vertices = len(vertices)
d.has_vertices = d.has_normals = True
d.num_uv_sets = 1
for attr in (d.vertices, d.normals, d.uv_sets):
    attr.update_size()
for i, (v, n) in enumerate(zip(vertices, normals)):
    d.vertices[i].x, d.vertices[i].y, d.vertices[i].z = v
    d.normals[i].x, d.normals[i].y, d.normals[i].z = n
    d.uv_sets[0][i].u = (i%segments)/segments
    d.uv_sets[0][i].v = (i//segments)%2
d.set_triangles(faces)
d.update_center_radius()
model.add_child(shape)
store(data, "Torch.nif")
