import json
import os
from pathlib import Path
from tempfile import TemporaryDirectory
from unittest.mock import patch
import time
import unittest

from locomotion.avatar import BodyStatus, BODY_TIMEOUT


class BodyStatusTests(unittest.TestCase):
    def test_side_partial_write_healing_and_expiry(self):
        with TemporaryDirectory() as folder:
            root = Path(folder)
            config = root/"game.json"
            config.write_text(json.dumps({"data": str(root/"Data")}))
            state = BodyStatus(config)
            report = root/"WebcamWalkBody.tsv"
            self.assertIsNone(state.current())
            report.write_bytes(b"1\t150.5\t80\t100\t70\t95\t0\t100\t90210")
            expected = dict(hp=150.5, head=80, torso=100, leftArm=70, rightArm=95, leftLeg=0, rightLeg=100)
            self.assertEqual(state.current(), expected)
            with patch("locomotion.avatar.time.time", return_value=report.stat().st_mtime-.015):
                self.assertEqual(state.current(), expected)
            report.write_bytes(b"1\t150")
            self.assertEqual(state.current(), expected)
            report.write_bytes(b"1\t150.5\t80\t100\t70\t95\t100\t100\t90210")
            self.assertEqual(state.current()["leftLeg"], 100)
            old = time.time()-BODY_TIMEOUT-1
            os.utime(report,(old,old))
            self.assertIsNone(state.current())
            report.unlink()
            self.assertIsNone(state.current())

    def test_nonfinite_report_and_custom_origin(self):
        with TemporaryDirectory() as folder:
            root = Path(folder)
            cfg = root/"game.json"
            cfg.write_text(json.dumps({"report": str(root/"WebcamWalkAppearance.tsv")}))
            state = BodyStatus(cfg)
            state.path.write_bytes(b"1\t100\t100\t100\tNaN\t100\t100\t100\t90210")
            self.assertIsNone(state.current())
