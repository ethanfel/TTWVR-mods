"""Build a private skinned Vault 101 avatar from the player's Fallout Data folder.

Preparation dependencies: PyFFI 2.2.3, NumPy and Pillow. The viewer needs none of them.
BSA layout follows TTWVR Physical Lockpicking's GPL-3.0-only prepare_hands.py.
"""
import argparse
import base64
import io
import json
from pathlib import Path
import struct
import time
import zlib

import numpy as np
from PIL import Image
if not hasattr(time, "clock"):
    time.clock = time.perf_counter
from pyffi.formats.nif import NifFormat


class Archive:
    def __init__(self, path):
        self.path = path
        with path.open("rb") as stream:
            magic, version, offset, self.flags, folders, count, _, name_size, _ = struct.unpack("<4s8I", stream.read(36))
            if magic != b"BSA\0" or version != 104:
                raise ValueError(f"Unsupported archive {path}")
            stream.seek(offset)
            groups = [struct.unpack("<QII", stream.read(16))[1] for _ in range(folders)]
            entries = []
            for size in groups:
                directory = stream.read(stream.read(1)[0]).rstrip(b"\0").lower()
                for _ in range(size):
                    _, length, at = struct.unpack("<QII", stream.read(16))
                    entries.append((directory, length, at))
            names = stream.read(name_size).lower().split(b"\0")
            assert len(entries) == count and len(names) >= count
            self.index = {d+b"\\"+n: (size, at) for (d, size, at), n in zip(entries, names)}

    def read(self, name):
        size, at = self.index[name.lower().encode("cp1252")]
        with self.path.open("rb") as stream:
            stream.seek(at)
            data = stream.read(size & 0x3fffffff)
        if self.flags & 0x100:
            data = data[1+data[0]:]
        if bool(self.flags & 4) != bool(size & 0x40000000):
            wanted, = struct.unpack("<I", data[:4])
            data = zlib.decompress(data[4:])
            if len(data) != wanted:
                raise ValueError(name)
        return data


PARENTS = {"Pelvis": None, "Spine2": "Pelvis", "Head": "Spine2"}
for side in ("L", "R"):
    for bone, parent in (("UpperArm", "Spine2"), ("Forearm", "UpperArm"), ("Hand", "Forearm"),
                         ("Thigh", "Pelvis"), ("Calf", "Thigh"), ("Foot", "Calf")):
        PARENTS[f"{side} {bone}"] = parent if parent in PARENTS else f"{side} {parent}"


def target_bone(name):
    name = name.decode().removeprefix("Bip01 ")
    if name in PARENTS:
        return name
    if name.startswith(("Spine", "Neck")) or "Clavicle" in name:
        return "Spine2"
    side = name[:1]
    if side in ("L", "R"):
        if "Fore" in name: return side+" Forearm"
        if "UpArm" in name: return side+" UpperArm"
        if "Finger" in name or "Thumb" in name: return side+" Hand"
        if "Thigh" in name: return side+" Thigh"
        if "Calf" in name: return side+" Calf"
        if "Toe" in name: return side+" Foot"
    return "Pelvis"


def xyz(points):
    # Fallout faces +Y with its left at -X. Viewer faces +Z, Y is up.
    return np.asarray(points)[..., [0, 2, 1]] * [-1, 1, 1]



def fallout_walk(meshes, frames=48):
    """Bake model-space directions from the stock third-person forward walk."""
    def read(path):
        nif = NifFormat.Data()
        nif.read(io.BytesIO(meshes.read("meshes\\characters\\_male\\" + path)))
        return nif.roots[0]

    root = read("skeleton.nif")
    clip = read(r"locomotion\male\mtforward.kf")
    tracks = {b.node_name: b.interpolator for b in clip.controlled_blocks
              if isinstance(b.interpolator, NifFormat.NiTransformInterpolator)}
    neutral = {}
    nodes = []
    def collect(node, parent):
        if not isinstance(node, NifFormat.NiNode):
            return
        name = node.name
        neutral[name] = xyz(np.asarray(node.get_transform(root).as_list())[3, :3])
        nodes.append((name, parent, np.array(node.get_transform().as_list())))
        for child in node.children:
            collect(child, name)
    collect(root, None)

    sides = ("L", "R")
    segments = [(side, start, end) for chain in (("UpperArm","Forearm","Hand"), ("Thigh","Calf","Foot"))
                for side in sides for start,end in zip(chain, chain[1:])]
    def name(side, joint):
        return f"Bip01 {side} {joint}".encode()
    def pitch(points, side):
        toe = points[name(side,"Toe0")] - points[name(side,"Foot")]
        return np.arctan2(toe[1], toe[2])

    def channel(keys, values, t, rotation):
        i = int(np.searchsorted([k.time for k in keys], t, side="right"))
        if not i or i == len(keys):
            return values[0 if i == 0 else -1]
        a, b = values[i-1], values[i]
        if rotation and a @ b < 0:
            b = -b
        u = (t - keys[i-1].time) / (keys[i].time - keys[i-1].time)
        return (1-u)*a + u*b

    def quat(q):
        return np.array([q.w,q.x,q.y,q.z])
    def rotation_matrix(q):
        w,x,y,z = q / np.linalg.norm(q)
        # NIF transforms use row vectors.
        return [[1-2*(y*y+z*z),2*(x*y+w*z),2*(x*z-w*y)],
                [2*(x*y-w*z),1-2*(x*x+z*z),2*(y*z+w*x)],
                [2*(x*z+w*y),2*(y*z-w*x),1-2*(x*x+y*y)]]

    animated = {}
    for n, obj in tracks.items():
        d = obj.data
        rotations = list(d.quaternion_keys) if d and d.num_rotation_keys else []
        translations = list(d.translations.keys) if d else []
        animated[n] = (obj, rotations, [quat(k.value) for k in rotations],
                       translations, [np.array(k.value.as_list()) for k in translations])

    samples, lift = [], []
    for i in range(frames):
        t = clip.start_time + i*(clip.stop_time-clip.start_time)/frames
        world, points = {}, {}
        for n, parent, bind in nodes:
            local = bind.copy()
            if n in animated:
                obj, rk, rv, tk, tv = animated[n]
                q = channel(rk, rv, t, True) if rk else quat(obj.rotation)
                if np.max(np.abs(q)) < 2 and np.linalg.norm(q) > .01:
                    local[:3,:3] = rotation_matrix(q)
                translation = channel(tk,tv,t,False) if tk else np.array(obj.translation.as_list())
                if np.max(np.abs(translation)) < 1e5:
                    local[3,:3] = translation
            world[n] = local @ world[parent] if parent else local
            points[n] = xyz(world[n][3,:3])
        directions = []
        for side, start, end in segments:
            v = points[name(side,end)] - points[name(side,start)]
            directions.append((v / np.linalg.norm(v)).round(5).tolist())
        delta = points[b"Bip01 Pelvis"] - neutral[b"Bip01 Pelvis"]
        samples.append(dict(limbs=directions, feet=[round(pitch(neutral,s)-pitch(points,s),5) for s in sides],
                            hips=delta[:2].round(4).tolist()))
        lift.append(points[name("L","Foot")][1] - points[name("R","Foot")][1])
    peak = int(np.argmax(lift))
    return samples[peak:] + samples[:peak]


def prepare(data_dir):
    meshes = Archive(data_dir/"Fallout - Meshes.bsa")
    textures = [Archive(p) for p in sorted(data_dir.glob("Fallout - Textures*.bsa"))]
    result = dict(bones=[], parts=[], textures={}, walk=fallout_walk(meshes))
    bind = {}
    assets = [r"armor\vaultsuitarmor\m\outfitm", r"characters\_male\lefthand", r"characters\_male\righthand",
              r"characters\head\headhuman", r"characters\head\eyelefthuman", r"characters\head\eyerighthuman",
              r"characters\hair\hairmessy01"]
    def read_texture(tex):
        return next(archive for archive in textures if tex.encode("cp1252") in archive.index).read(tex)
    for asset in assets:
        nif = NifFormat.Data()
        nif.read(io.BytesIO(meshes.read("meshes"+chr(92)+asset+".nif")))
        root = nif.roots[0]
        if not bind:
            for node in nif.get_global_iterator():
                if isinstance(node, NifFormat.NiNode):
                    name = node.name.decode().removeprefix("Bip01 ")
                    if name in PARENTS:
                        bind[name] = np.array(node.get_transform(root).as_list())[3, :3]
            for name, parent in PARENTS.items():
                result["bones"].append(dict(name=name, parent=parent, at=xyz(bind[name]).round(4).tolist()))
        role = "hair" if "hair" in asset else "head"
        append_geometry(result, nif, read_texture, bind, role)
    return result


def append_geometry(result, nif, read_texture, bind, role, swaps=None, default_tex="", tint=None, weapon_mount=None, face=None, wrist_mount=None, wearing_pipboy=False, skin_override=(), weapon_hand="R Hand"):
    root = nif.roots[0]
    swaps = swaps or {}
    shapes = [g for g in nif.get_global_iterator() if isinstance(g,NifFormat.NiTriBasedGeom)]
    for index,geom in enumerate(shapes):
        label = geom.name.decode().strip().lower()
        if ((wearing_pipboy and label.startswith("pipboyoff")) or
                (not wearing_pipboy and label.startswith(("pipboyon", "pipboy0n"))) or
                (role == "wrist" and label.startswith("pipboylighteffect"))):
            continue
        if role == "hair_hat" and label.startswith("nohat"):
            continue
        if "meat" in label or (label == "hat" and role not in ("headgear", "hair_hat")):
            continue
        if geom.flags & 1 and not (role == "hair_hat" and label == "hat"):
            continue
        prop = next((p for p in geom.properties if getattr(p, "texture_set", None)), None)
        if not prop: continue
        is_hair = role in ("hair", "hair_hat") or bool(getattr(prop.shader_flags, "sf_hair", 0))
        tex = prop.texture_set.textures[0].decode().lower()
        is_skin = int(prop.shader_type) == 14
        race_texture = skin_override[0] if skin_override and is_skin else ""
        tex = swaps.get((index,label), race_texture or default_tex or tex).replace("/", "\\").lower()
        if not tex.startswith("textures\\"):
            tex = "textures\\" + tex
        tone = face.optional(face.model.with_suffix(".egt")) if face and role in ("face","body","skin") else None
        if face and skin_override and is_skin and skin_override[1]:
            tone = face.optional("meshes\\" + skin_override[1]) or tone
        texture_key = tex + ("#" + str(face.model) if tone else "")
        if texture_key not in result["textures"]:
            image = Image.open(io.BytesIO(read_texture(tex))).convert("RGBA")
            image.thumbnail((1024, 1024), Image.Resampling.LANCZOS)
            if tone:
                from .facegen import complexion
                image = complexion(image, tone, face.weights)
            buf = io.BytesIO()
            fmt = "png" if image.getchannel("A").getextrema()[0] < 255 or is_hair else "jpeg"
            if fmt=="jpeg": image=image.convert("RGB")
            image.save(buf, fmt, quality=91)
            result["textures"][texture_key] = "data:image/"+fmt+";base64,"+base64.b64encode(buf.getvalue()).decode()
        vertices = np.array([[*v.as_list(), 1.] for v in geom.data.vertices])
        count = len(vertices)
        if face and role in ("face", "head", "hair", "hair_hat", "eyes", "headgear"):
            delta = face.offsets(label, count, len(shapes) == 1)
            if delta is not None:
                vertices[:, :3] += delta
        coords = np.zeros((count, 3))
        weights = np.zeros((count, len(PARENTS)))
        skin = geom.skin_instance
        if skin:
            for i, bone in enumerate(skin.bones):
                entry = skin.data.bone_list[i]
                world = np.array(entry.get_transform().as_list()) @ np.array(bone.get_transform(skin.skeleton_root).as_list())
                ids = np.array([w.index for w in entry.vertex_weights], dtype=int)
                ws = np.array([w.weight for w in entry.vertex_weights])
                if len(ids):
                    coords[ids] += (vertices[ids] @ world)[:, :3] * ws[:, None]
                    weights[ids, list(PARENTS).index(target_bone(bone.name))] += ws
            if np.any(weights.sum(axis=1) < .001):
                raise ValueError(f"{label} has unweighted vertices")
            coords /= weights.sum(axis=1, keepdims=True)
        else:
            transform = np.array(geom.get_transform(root).as_list())
            if role == "weapon":
                coords = (vertices @ transform @ weapon_mount)[:, :3]
                joint = weapon_hand
            elif role == "wrist" and wrist_mount is not None:
                coords = (vertices @ transform @ wrist_mount)[:, :3]
                joint = "L Forearm"
            else:
                joint = "Head" if role in ("face","head","hair","hair_hat","eyes","headgear") else "Pelvis"
                coords = (vertices @ transform)[:, :3] + bind[joint]
            weights[:, list(PARENTS).index(joint)] = 1.
        joints = np.argsort(-weights, axis=1)[:, :4]
        weights = np.take_along_axis(weights, joints, axis=1)
        weights /= weights.sum(axis=1, keepdims=True)
        result["parts"].append(dict(name=label, role=role, tex=texture_key, hair=is_hair, tint=tint if is_hair else None,
            pos=xyz(coords).round(4).ravel().tolist(),
            uv=np.array([(p.u,p.v) for p in geom.data.uv_sets[0]]).round(5).ravel().tolist(),
            indices=np.array(geom.data.get_triangles()).ravel().tolist(),
            joints=joints.ravel().tolist(), weights=weights.round(5).ravel().tolist()))



if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("data", type=Path)
    parser.add_argument("--output", type=Path, default=Path(__file__).resolve().parents[1]/"build/avatar/wanderer.json")
    args = parser.parse_args()
    model = prepare(args.data)
    args.output.parent.mkdir(parents=True, exist_ok=True)
    tmp = args.output.with_suffix(".tmp")
    tmp.write_text(json.dumps(model, separators=(",", ":"), allow_nan=False), encoding="utf8")
    tmp.replace(args.output)
    print(f"{args.output}: {len(model['parts'])} meshes, {len(model['bones'])} bones, {len(model['textures'])} textures")
