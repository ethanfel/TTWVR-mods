from contextlib import ExitStack
from dataclasses import asdict
import gzip
import json
from pathlib import Path
import sys
import tempfile
import time
import unittest
from unittest.mock import Mock, patch

import numpy as np

from locomotion import live
from locomotion.diagnostics import PlaytestLog
from locomotion.gait import Calibration, Gait, observation
from test_turns import pose


class PlaytestTests(unittest.TestCase):
    def test_numpy_gait_values_survive_walking_to_a_stop(self):
        with tempfile.TemporaryDirectory() as directory, PlaytestLog(Path(directory)) as log:
            gait = Gait(Calibration([0.,0.], [0.,1.], 124., 123., -62., .03, .75, .40, -34.), .85, .7)
            log.arm({})
            for frame, speed in enumerate((.5, 0., .5)):
                t = time.perf_counter()
                gait.output_value = np.float32(speed)
                log.frame(np.int64(frame), t, t, t, [], None, gait, arms=[], output=gait.output_value)
            log.end("disarmed")
            with gzip.open(log.path, "rt") as saved:
                rows = [json.loads(line) for line in saved]
            self.assertIsNone(log.error)
            self.assertEqual([row["output"] for row in rows[1:-1]], [.5, 0., .5])
            self.assertIs(rows[2]["confirmed_step"], False)
            self.assertEqual(rows[-1]["frames"], 3)

    def test_logging_error_does_not_end_session_or_prevent_rearming(self):
        with tempfile.TemporaryDirectory() as directory, PlaytestLog(Path(directory)) as log:
            for invalid in (object(), float("nan")):
                log.arm({"bad_field": invalid})
                self.assertIsNone(log.file)
                self.assertTrue(log.error)
            log.arm({})
            self.assertIsNotNone(log.file)
            self.assertIsNone(log.error)

    def test_live_arm_walk_hide_far_leg_disarm_rearm(self):
        # Exercise the same UI actions and sender path used by the desktop shortcut.
        clock = time.perf_counter()
        index = 0
        camera, estimator, sender = Mock(), Mock(), Mock()
        camera.failure = None
        estimator.provider = "replay"
        sender.send.side_effect = lambda value, t, *, step=False, evidence=None: value
        img = np.zeros((320, 640, 3), dtype=np.uint8)
        def poll(window):
            nonlocal index, clock
            index += 1
            clock += 1 / 30
            points = [list(p) for p in pose(index/30, 1.57, 1.2)]
            if 100 <= index < 125:
                for pt in points[6:]:
                    pt[2] = .1
            arms = [[40.+index, 80., .9]]*4
            estimator.estimate.side_effect = lambda img, box, include_arms=False: points + (arms if include_arms else [])
            camera.latest = (clock-.004, img, 30., index)
            return 255, {3:"arm", 150:"disarm", 155:"arm", 158:"quit"}.get(index)

        with tempfile.TemporaryDirectory() as directory, ExitStack() as patches:
            root = Path(directory)
            settings = live.tomllib.loads((live.ROOT/"settings.toml").read_text())
            settings["avatar"] = {"enabled": False}
            patches.enter_context(patch.object(live.tomllib, "load", return_value=settings))
            cc = settings["camera"]
            cal = Calibration([0.,0.], [0.,1.], 124., 123., -62., .03, .75, .40, -34.)
            profile = dict(camera=[cc[k] for k in ("device", "width", "height", "roi")],
                           rotation=0, gait=asdict(cal))
            saved = root/"calibration.json"
            saved.write_text(json.dumps(profile))
            out = root/"playtests"
            patches.enter_context(patch.object(sys, "argv", ["live", "--send", "--playtest-log", str(out),
                                                           "--calibration", str(saved)]))
            patches.enter_context(patch.object(time, "perf_counter", side_effect=lambda: clock))
            for name, obj in (("Camera",camera),("Estimator",estimator),("Sender",sender),("PromptPlayer",Mock())):
                patches.enter_context(patch.object(live, name, return_value=obj))
            for name in ("namedWindow", "destroyAllWindows", "setMouseCallback", "imshow"):
                patches.enter_context(patch.object(live.cv2,name))
            patches.enter_context(patch.object(live.TrackerControls, "poll", side_effect=poll))
            live.main()
            sessions = []
            for path in out.glob("*.jsonl.gz"):
                with gzip.open(path, "rt", encoding="utf-8") as f:
                    sessions.append([json.loads(line) for line in f])
            first, second = sorted(sessions, key=lambda rows: rows[1]["frame"])
            self.assertEqual((first[0]["type"],first[-1]["reason"]), ("arm","disarmed"))
            self.assertEqual([r["frame"] for r in first[1:-1]], list(range(3,150)))
            self.assertEqual([r["frame"] for r in second[1:-1]], list(range(155,158)))
            self.assertEqual(second[-1]["reason"], "quit")
            self.assertEqual(first[0]["landmarks"][7], "right_knee")
            self.assertEqual(first[0]["observation_columns"][-1], "hip_span_y")
            self.assertEqual(len(first[0]["observation_columns"]), len(next(r["observation"] for r in first[1:-1] if r["accepted"])))
            self.assertTrue(any(r["requested"] > .2 for r in first[1:-1]))
            self.assertTrue(any(r["confirmed_step"] for r in first[1:-1]))
            self.assertTrue(all(r["output"] > 0 for r in first[1:-1] if r["confirmed_step"]))
            self.assertEqual(first[0]["arm_landmarks"], ["left_elbow", "left_wrist", "right_elbow", "right_wrist"])
            self.assertEqual(len(first[1]["points"]), 12)
            self.assertEqual(first[1]["arm_points"], [[43.,80.,.9]]*4)
            loss = next(r for r in first if r.get("frame") == 110)
            self.assertEqual(loss["points"][7][2], .1)
            self.assertIn("right knee", loss["detail"])
            self.assertEqual((loss["gait_reason"],loss["output"]), ("missing_observation",0.))
            self.assertGreaterEqual(sender.request_diagnostics.call_count, 9)
            replay = Gait(Calibration(**first[0]["calibration"]),
                          settings["gait"]["max_axis"],settings["gait"]["stop_seconds"])
            for row in first[1:-1]:
                sample = observation(row["points"], .35, allow_partial=True) if row["accepted"] else None
                points = row["points"] if row["tracking"] and row["fresh"] else None
                self.assertAlmostEqual(replay.update_from_pose(row["capture_s"], sample, points, .35),
                                       row["requested"], places=7)

    def test_log_error_does_not_interrupt_walking(self):
        with tempfile.TemporaryDirectory() as directory:
            bad = Path(directory)/"file"
            bad.touch()
            with PlaytestLog(bad) as log:
                log.arm({})
                self.assertTrue(log.error)
                self.assertIsNone(log.file)
                self.assertFalse(log.probe_due(time.perf_counter()))

    def test_camera_evidence_matches_only_a_fresh_movement_sample(self):
        from locomotion.output import PACKET, TTL
        with patch("locomotion.output.socket.socket") as sock:
            sender = live.Sender(37946)
            now = time.perf_counter()
            sender.send(.4, now, evidence=2)
            packets = [PACKET.unpack(call.args[0]) for call in sock.return_value.sendto.call_args_list]
            self.assertEqual([row[0] for row in packets], [b"WCL1", b"WCE1"])
            self.assertEqual(packets[0][1], packets[1][1])
            self.assertEqual(packets[1][2], 2.)
            sock.return_value.sendto.reset_mock()
            sender.send(.4, now-TTL-1., evidence=3)
            packets = [PACKET.unpack(call.args[0]) for call in sock.return_value.sendto.call_args_list]
            self.assertEqual([(p[0], p[2]) for p in packets], [(b"WCL1", 0.)])

    def test_diagnostic_packet_is_separate_from_movement(self):
        with patch("locomotion.output.socket.socket") as sock:
            sender = live.Sender(12345)
            sender.request_diagnostics()
            sock.return_value.sendto.assert_called_once_with(b"WCD1", ("127.0.0.1",12345))
