import sys
import time
import unittest
import weakref
from contextlib import ExitStack
from unittest.mock import Mock, patch

import numpy as np

from locomotion import live
from test_turns import pose


class TrackerIdleTests(unittest.TestCase):
    def replay(self, timeout, manual_at=None):
        clock = 20.
        frame = 0
        sleeping_polls = []
        cameras = []
        models = []
        image = np.zeros((320, 640, 3), dtype=np.uint8)
        sender = Mock()
        sender.send.side_effect = lambda speed, *args, **kw: speed
        playtest = Mock()
        playtest.file = None
        playtest.error = None

        class Camera:
            failure = None
            def __init__(self, settings):
                self.closed = False
                cameras.append(self)
            @property
            def latest(self):
                return clock, image, 20., frame
            def close(self):
                self.closed = True

        class Model:
            provider = "replay"
            def __init__(self, settings):
                models.append(weakref.ref(self))
            def estimate(self, *args, **kwargs):
                if frame < 90 and not (40 <= frame < 45):
                    return pose(0., 0.)  # Standing still with one short occlusion.
                return [[0., 0., 0.]] * 12

        def poll(window, delay=1):
            nonlocal clock, frame
            if delay == 100:
                self.assertTrue(cameras[-1].closed)
                self.assertIsNone(models[-1]())
                self.assertEqual(sender.send.call_args.args[0], 0.)
                sleeping_polls.append(frame)
                clock += 5
                return (255, "resume") if len(sleeping_polls) == 4 else (255, None)
            frame += 1
            clock += .05
            if len(cameras) == 2 and len(sleeping_polls) == 4:
                return 255, "quit"
            if frame > 170:
                self.fail("Tracker never slept")
            return (ord("p"), None) if frame == manual_at else (255, None)

        with ExitStack() as patches:
            settings = live.tomllib.loads((live.ROOT / "settings.toml").read_text())
            settings["pose"]["idle_timeout_seconds"] = timeout
            settings["avatar"]["enabled"] = False
            patches.enter_context(patch.object(live.tomllib, "load", return_value=settings))
            patches.enter_context(patch.object(sys, "argv", ["live"]))
            for name, obj in (("Camera", Camera), ("Estimator", Model)):
                patches.enter_context(patch.object(live, name, obj))
            patches.enter_context(patch.object(live, "Sender", return_value=sender))
            patches.enter_context(patch.object(live.PlaytestLog, "__enter__", return_value=playtest))
            patches.enter_context(patch.object(live.TrackerControls, "poll", side_effect=poll))
            patches.enter_context(patch.object(time, "perf_counter", side_effect=lambda: clock))
            for name in ("namedWindow", "setMouseCallback", "imshow", "destroyAllWindows"):
                patches.enter_context(patch.object(live.cv2, name))
            live.main()
        playtest.end.assert_called_once_with("idle")
        self.assertEqual(len(cameras), 2)
        self.assertTrue(cameras[1].closed)
        self.assertEqual(len(set(sleeping_polls)), 1)
        return sleeping_polls[0]

    def test_standing_and_brief_loss_stay_active_then_sleep_and_wake(self):
        slept_at = self.replay(1.)
        self.assertGreaterEqual(slept_at, 109)
        self.assertLess(slept_at, 125)

    def test_zero_timeout_allows_manual_pause(self):
        self.assertEqual(self.replay(0., manual_at=150), 150)
