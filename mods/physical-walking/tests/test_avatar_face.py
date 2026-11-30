import struct
import unittest

from tools.gear_catalog import read_report

try:
    import numpy as np
    from PIL import Image
    from tools.facegen import combined, complexion, read_face, vertex_offsets
except ImportError:
    np = None


class ReportTests(unittest.TestCase):
    def test_face_revision_keeps_equipment_slot_six(self):
        slots = ["0"] * 20
        slots[6] = "@FalloutNV.esm:15038"
        prefix = ["3", "0", "0", "0", "0", "0", "0", "0", "0", "$1011121314151617"]
        state = read_report("\t".join(prefix + slots + ["90210"]))
        self.assertEqual(state["face_tag"], "1011121314151617")
        self.assertEqual(state["worn"], ["falloutnv.esm:015038"])
        prefix[-1] = "$tag"
        with self.assertRaises(ValueError):
            read_report("\t".join(prefix + slots + ["90210"]))


@unittest.skipIf(np is None, "Face preparation requires NumPy and Pillow")
class FaceTests(unittest.TestCase):
    def test_morph_includes_asymmetry_and_checks_extra_vertices(self):
        header = struct.pack("<8sIII44x", b"FREGM002", 2, 50, 30)
        mode = struct.pack("<f6h", .5, 2, -4, 0, 0, 0, 3)
        basis = header + mode * 80
        weights = combined([1.] + [0.] * 129, {"FGGA": [2.] + [0.] * 29})
        self.assertIsNone(vertex_offsets(basis, weights, 1))
        np.testing.assert_allclose(vertex_offsets(basis, weights, 1, True), [[3., -6., 0.]])
        with self.assertRaises(ValueError):
            vertex_offsets(basis[:-1], weights, 2)

    def test_texture_planes_are_signed_and_bottom_up_and_preserve_alpha(self):
        header = struct.pack("<8s4I40x", b"FREGT003", 2, 1, 50, 0)
        mode = struct.pack("<f6b", 1., 20, -10, 0, 2, -30, 3)
        img = Image.new("RGBA", (1, 2), (100, 100, 100, 77))
        result = complexion(img, header + mode * 50, [0.]*80 + [1.] + [0.]*49)
        self.assertEqual(result.getpixel((0, 0)), (90, 102, 103, 77))
        self.assertEqual(result.getpixel((0, 1)), (120, 100, 70, 77))

    def test_snapshot_rejects_corrupt_payload_and_cross_save_tag(self):
        values = bytes(520)
        digest = 14695981039346656037
        for byte in values:
            digest = ((digest ^ byte) * 1099511628211) & 0xffffffffffffffff
        tag = f"{digest:016x}"
        data = b"WWFG0001" + tag.encode() + values
        self.assertEqual(read_face(data, tag), (0.,) * 130)
        for buf, expected in ((data, "0"*16), (data[:-1], tag), (data[:-1]+b"x", tag)):
            with self.assertRaises(ValueError):
                read_face(buf, expected)
