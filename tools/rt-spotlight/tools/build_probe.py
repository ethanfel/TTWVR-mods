"""Build an MO2 fixture from original NIF and ESP records."""
import io
import os
from pathlib import Path
import struct
import subprocess
import sys
import time
from zipfile import ZIP_DEFLATED, ZipFile, ZipInfo

# PyFFI 2.2.3 references the pre-3.8 timer.
if not hasattr(time, "clock"):
    time.clock = time.perf_counter
from pyffi.formats.nif import NifFormat as N

ROOT = Path(__file__).resolve().parent.parent
MODEL = "RTSpotProbe\\LightPair.nif"


def make_model():
    model = N.NiNode()
    model.name = b"FieldLight"
    model.flags = 14
    for kind, name, side, color in (
        (N.NiPointLight, b"FLControlPoint", -12, (0, 1, 0)),
        (N.NiSpotLight, b"FLExplicitSpot", 12, (1, 0, 0)),
    ):
        light = kind()
        light.name = name
        light.flags = 14
        light.translation.x = side
        light.switch_state = True
        light.dimmer = 3.8
        light.diffuse_color.r, light.diffuse_color.g, light.diffuse_color.b = color
        # PyFFI uses the generic NIF field names. The lab checks the loaded
        # runtime radius as well as the light color and brightness.
        light.specular_color.r = light.specular_color.g = 700.0
        light.constant_attenuation = 1.0
        light.linear_attenuation = 0.001
        if kind is N.NiSpotLight:
            light.cutoff_angle = 18.0
            light.unknown_float = 10.0
            light.exponent = 2.0
        model.add_child(light)
        model.add_effect(light)

    data = N.Data(version=0x14020007, user_version=11, user_version_2=34)
    data.header.endian_type = 1
    data.roots = [model]
    stream = io.BytesIO()
    data.write(stream)
    return stream.getvalue()


def record(tag, form_id, fields):
    data = b"".join(struct.pack("<4sH", name, len(value)) + value for name, value in fields)
    return struct.pack("<4sIIIIHH", tag, len(data), 0, form_id, 0, 15, 0) + data


def make_plugin():
    header = record(b"TES4", 0, [
        (b"HEDR", struct.pack("<fII", 1.34, 2, 0x801)),
        (b"CNAM", b"TTWVR RT Spotlight\0"),
        (b"MAST", b"FalloutNV.esm\0"),
        (b"DATA", bytes(8)),
    ])
    lamp = record(b"LIGH", 0x01000800, [
        (b"EDID", b"RTSpotProbePair\0"),
        (b"OBND", struct.pack("<6h", -14, -2, -2, 14, 2, 2)),
        (b"FULL", b"RT spotlight test pair\0"),
        (b"MODL", MODEL.encode("ascii") + b"\0"),
        (b"DATA", struct.pack("<iI4BIffIf", -1, 700, 0, 255, 0, 0, 1, 1, 90, 0, 0)),
        (b"FNAM", struct.pack("<f", 3.8)),
    ])
    group = struct.pack("<4sI4sIII", b"GRUP", 24 + len(lamp), b"LIGH", 0, 0, 0)
    return header + group + lamp


def main():
    out = ROOT / "build" / "TTWVR-RT-Spotlight-Probe.zip"
    out.parent.mkdir(exist_ok=True)
    with ZipFile(out, "w") as z:
        for name, content in (("RTSpotProbe.esp", make_plugin()),
                              ("meshes/" + MODEL.replace("\\", "/"), make_model())):
            entry = ZipInfo(name, (2026, 1, 1, 0, 0, 0))
            entry.create_system = 3
            entry.external_attr = 0o100644 << 16
            z.writestr(entry, content, compress_type=ZIP_DEFLATED)
    print(out)


if __name__ == "__main__":
    # PyFFI writes the NIF string table in Python set iteration order.
    if os.environ.get("PYTHONHASHSEED") != "0":
        subprocess.run([sys.executable, __file__], check=True,
                       env={**os.environ, "PYTHONHASHSEED": "0"})
    else:
        main()
