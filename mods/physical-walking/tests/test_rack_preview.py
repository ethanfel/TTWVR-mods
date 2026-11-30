import tempfile
import unittest
from pathlib import Path
from types import SimpleNamespace

import cv2
import numpy as np

from locomotion.rack import FLOOR
from locomotion.rack_preview import load_rack_preview, load_rack_setup


class RackPreviewTests(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.ini = Path(temp.name) / "rack.ini"
        self.key = "1.1 -.54 .82 .56 .78"
        self.text = ("[RackGhost]\nEnabled=1\nHandCorner=2\nMeasureRearPost=1\n"
                     "MeasureTopBar=1\n[RackGhostFit]\nInteriorV1=" + self.key +
                     "\nTopBarV1=" + self.key + " -.46 1.91 .62 .48 1.92 .61\n"
                     "RearPostV1=" + self.key + " .05 1.01 -.23 .07 1.63 -.20\n")

    def load(self, text):
        self.ini.write_text(text)
        return load_rack_preview(self.ini)

    def test_measured_parts_belong_to_this_footprint_and_respect_switches(self):
        original = self.load(self.text).panel
        for key, replacement in (("RearPostV1=1.1", "RearPostV1=1.2"),
                                 ("TopBarV1=1.1", "TopBarV1=1.2"),
                                 ("TopBarV1=1.1", "TopBarV1=bad"),
                                 ("MeasureRearPost=1", "RearCenterPost=0\nMeasureRearPost=1")):
            with self.subTest(key=key, replacement=replacement):
                panel = self.load(self.text.replace(key, replacement)).panel
                self.assertFalse(np.array_equal(original, panel))
        for text in (self.text.replace("Enabled=1","Enabled=0"), self.text.replace("Enabled=1","Enabled=1\nOpacity=0"),
                     self.text.replace("InteriorV1=", "OldInterior=")):
            self.assertIsNone(self.load(text))

    def test_controller_calibration_available_before_first_footprint(self):
        self.ini.write_text("[RackGhost]\nEnabled=1\nHandCorner=2\n")
        self.assertEqual(load_rack_setup(self.ini), (2, None))

    def test_camera_corners_map_in_order_and_shoes_need_registration(self):
        cage = self.load(self.text)
        expected = [[-.54,.82],[.56,.78],[.55,0],[-.55,0]]
        actual = cv2.perspectiveTransform(FLOOR[:,None,:], cage.to_metres)
        np.testing.assert_allclose(actual[:,0], expected, atol=1e-5)
        image = np.zeros((320,320,3), np.uint8)
        points = np.ones((12,3))
        points[:,:2] = 0
        cage.draw(image, None, points, .35)
        base = image.copy()
        floor = SimpleNamespace(to_floor=np.eye(3))
        cage.draw(image, floor, points, .35)
        self.assertFalse(np.array_equal(base, image))
        points[:,2] = 0
        cage.draw(image, floor, points, .35)
        np.testing.assert_array_equal(image, base)
