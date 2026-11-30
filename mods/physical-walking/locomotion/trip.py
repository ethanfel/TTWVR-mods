"""Fallout's last reported game-session distance and active draw hand."""
import json
import math
from pathlib import Path


def trip_path(config):
    try:
        values = json.loads(config.read_text(encoding="utf-8-sig"))
        origin = Path(values["report"] if "report" in values else values["data"])
        return origin.parent / "WebcamWalkTrip.tsv"
    except (OSError, ValueError, TypeError, KeyError):
        return None


def read_trip(path):
    if path is None:
        return None
    try:
        with path.open("rb") as stream:
            version, value, side = stream.read(65).strip().split(b"\t")
        metres = float(value)
        if version == b"1" and math.isfinite(metres) and metres >= 0 and side in (b"0", b"1"):
            return metres, int(side)
    except (OSError, ValueError):
        pass
    return None
