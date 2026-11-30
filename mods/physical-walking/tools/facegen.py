"""Apply Fallout's FaceGen basis files in NIF vertex space and DDS pixel space."""
import re
import struct
from pathlib import PureWindowsPath

import numpy as np
from PIL import Image

SIZES = (50, 30, 50)


def read_face(data, expected):
    if len(data) != 544 or data[:8] != b"WWFG0001" or not re.fullmatch("[0-9a-f]{16}", expected):
        raise ValueError("Incomplete face snapshot")
    values = data[24:]
    digest = 14695981039346656037
    for byte in values:
        digest = ((digest ^ byte) * 1099511628211) & 0xffffffffffffffff
    if expected.encode() != data[8:24] or f"{digest:016x}" != expected:
        raise ValueError("Waiting for matching face and gear reports")
    floats = struct.unpack("<130f", values)
    if not np.isfinite(floats).all():
        raise ValueError("Invalid face coefficients")
    return floats


def combined(player, race):
    if len(player) != sum(SIZES) or not np.isfinite(player).all():
        raise ValueError("Invalid player face")
    result = []
    offset = 0
    for field, size in zip(("FGGS", "FGGA", "FGTS"), SIZES):
        default = race.get(field, [0.] * size)
        if len(default) != size:
            raise ValueError("Invalid race face")
        result.extend(float(a + b) for a, b in zip(player[offset:offset+size], default))
        offset += size
    return tuple(result)


def basis_values(raw, offset, count, samples, dtype, coefficients):
    record = np.dtype([("scale", "<f4"), ("values", dtype, (samples,))])
    if len(raw) != offset + count * record.itemsize:
        raise ValueError("Invalid FaceGen basis length")
    matrix = np.frombuffer(raw, dtype=record, count=count, offset=offset)
    weights = np.asarray(coefficients, dtype=np.float32) * matrix["scale"]
    if not np.isfinite(weights).all():
        raise ValueError("Invalid FaceGen basis weights")
    # Avoid converting an entire EGT (up to 10 MB of int8) to floats per channel.
    return np.einsum("i,ij->j", weights, matrix["values"], dtype=np.float32, optimize=False)


def vertex_offsets(raw, coefficients, vertices, allow_extra=False):
    if len(raw) < 64 or raw[:8] != b"FREGM002":
        raise ValueError("Invalid FaceGen geometry")
    total, sym, asym = struct.unpack_from("<3I", raw, 8)
    if (sym, asym) != SIZES[:2] or not 0 < vertices <= total or (total != vertices and not allow_extra):
        return None
    offsets = basis_values(raw, 64, sym+asym, total*3, "<i2", coefficients[:80])
    return offsets.reshape(total, 3)[:vertices]


def complexion(image, raw, coefficients):
    if len(raw) < 64 or raw[:8] != b"FREGT003":
        raise ValueError("Invalid FaceGen texture")
    rows, cols, sym, asym = struct.unpack_from("<4I", raw, 8)
    if sym != 50 or asym or not 0 < max(rows, cols) <= 2048 or not min(rows, cols):
        raise ValueError("Unsupported FaceGen texture")
    offsets = basis_values(raw, 64, sym, 3*rows*cols, "i1", coefficients[80:])
    planes = offsets.reshape(3, rows, cols)[:, ::-1]
    rgba = np.array(image.convert("RGBA"))
    for channel, plane in enumerate(planes):
        layer = Image.fromarray(np.ascontiguousarray(plane)).resize(image.size, Image.Resampling.BILINEAR)
        rgba[..., channel] = np.clip(np.rint(rgba[..., channel] + np.asarray(layer)), 0, 255)
    return Image.fromarray(rgba)


class PartFace:
    def __init__(self, read, model, weights):
        self.read = read
        self.model = PureWindowsPath("meshes") / model
        self.weights = weights
        self.files = {}

    def optional(self, path):
        key = str(path)
        if key not in self.files:
            try:
                self.files[key] = self.read(key)
            except FileNotFoundError:
                self.files[key] = None
        return self.files[key]

    def offsets(self, label, vertices, single):
        whole = self.optional(self.model.with_suffix(".egm"))
        if whole:
            # Some EGMs append accessory/expression vertices after the base TRI vertices.
            extra = False
            if single and struct.unpack_from("<I", whole, 8)[0] != vertices:
                tri = self.optional(self.model.with_suffix(".tri"))
                extra = bool(tri and tri[:8] == b"FRTRI003" and len(tri) >= 64 and
                             struct.unpack_from("<I", tri, 8)[0] == vertices and
                             vertices + struct.unpack_from("<I", tri, 44)[0] == struct.unpack_from("<I", whole, 8)[0])
            return vertex_offsets(whole, self.weights, vertices, extra)
        # Fallout hair stores Hat and NoHat bases separately.
        shape = re.sub(r":\d+$", "", label)
        if not re.fullmatch(r"[\w -]+", shape):
            return None
        for stem in (self.model.stem + shape, shape):
            basis = self.optional(self.model.with_name(stem + ".egm"))
            if basis:
                return vertex_offsets(basis, self.weights, vertices)
        return None
