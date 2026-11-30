import unittest

import cv2
import numpy as np

from locomotion.controls import TrackerControls


class TrackerButtonTests(unittest.TestCase):
    def setUp(self):
        self.controls = TrackerControls()

    def render(self, width=405, calibrating=False, calibrated=True, armed=False):
        image = np.zeros((76, width, 3), dtype=np.uint8)
        self.controls.draw(image, calibrating=calibrating, calibrated=calibrated, armed=armed)

    def click(self, x, y=38):
        self.controls.mouse(cv2.EVENT_LBUTTONDOWN, x, y, 0, None)
        self.controls.mouse(cv2.EVENT_LBUTTONUP, x, y, 0, None)
        return self.controls.take()

    def test_portrait_and_landscape(self):
        for width in (405, 1280):
            self.render(width)
            cal, arm, quit_button = self.controls.buttons
            for button, expected in zip((cal, arm, quit_button), ("calibrate", "arm", "quit")):
                self.assertEqual(self.click((button[0]+button[1])//2), expected)
            self.assertIsNone(self.controls.take())
            self.assertIsNone(self.click(cal[1]+1))
            self.assertIsNone(self.click(cal[0]+20, 90))
            self.render(width, armed=True)
            self.assertEqual(self.click(arm[0]+20), "disarm")

    def test_bar_button_is_independent_and_disabled_while_walking(self):
        image=np.zeros((76,405,3),dtype=np.uint8)
        for armed in (False,True):
            self.controls.draw(image,calibrating=False,calibrated=True,armed=armed,rack=True,top_bar=True,rear_post=True)
            rack,bar,post=self.controls.buttons[2:5]
            self.assertEqual(self.click((post[0]+post[1])//2),None if armed else "rear_post")
            self.assertEqual(self.click((rack[0]+rack[1])//2),None if armed else "rack")
            self.assertEqual(self.click((bar[0]+bar[1])//2),None if armed else "top_bar")

    def test_idle_rack_button_wakes_into_alignment(self):
        from unittest.mock import patch
        def press_rack(window, delay):
            button = next(b for b in self.controls.buttons if b[2] == "rack")
            return 255, self.click((button[0] + button[1]) // 2)
        with patch.object(cv2, "imshow"), patch.object(self.controls, "poll", side_effect=press_rack):
            self.assertEqual(self.controls.wait_for_resume("Tracker", "Tracking paused", rack=True), "rack")

    def test_disabled_buttons_and_drag(self):
        self.render(calibrated=False)
        self.assertIsNone(self.click(250))
        self.assertEqual(self.click(100), "calibrate")
        self.render(calibrating=True)
        self.assertIsNone(self.click(100))
        self.assertIsNone(self.click(250))
        self.assertEqual(self.click(365), "quit")
        self.render()
        self.controls.mouse(cv2.EVENT_LBUTTONDOWN, 100, 38, 0, None)
        self.controls.mouse(cv2.EVENT_LBUTTONUP, 250, 38, 0, None)
        self.assertIsNone(self.controls.take())
        self.controls.mouse(cv2.EVENT_LBUTTONDOWN, 250, 38, 0, None)
        self.render(calibrating=True)
        self.controls.mouse(cv2.EVENT_LBUTTONUP, 250, 38, 0, None)
        self.assertIsNone(self.controls.take())
