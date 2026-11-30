import json
from pathlib import Path
from tempfile import TemporaryDirectory
import unittest

from locomotion.trip import read_trip, trip_path


class FalloutTripTests(unittest.TestCase):
    def test_trip_and_hand_from_custom_game_directory(self):
        with TemporaryDirectory() as directory:
            root = Path(directory)
            cfg = root / "game.json"
            cfg.write_text(json.dumps({"report": str(root / "WebcamWalkAppearance.tsv")}))
            path = trip_path(cfg)
            self.assertIsNone(read_trip(path))
            for raw, expected in [(b"1\t1234\t0\n", (1234, 0)), (b"1\t0\t1", (0, 1)),
                                  (b"1\tNaN\t1", None), (b"1\t22\t", None), (b"1\t10\t3", None)]:
                path.write_bytes(raw)
                self.assertEqual(read_trip(path), expected)
