"""Local, timestamped playtest traces. The live loop supplies only processed landmarks."""
import ctypes
from datetime import datetime, timezone
import gzip
import json
import math
import os
import sys
import time

import numpy as np

LANDMARKS = [f"{side}_{joint}" for side in ("left", "right")
             for joint in ("hip", "knee", "ankle", "big_toe", "heel", "shoulder")]
OBSERVATION = ["stride_x", "stride_y", "standing_height", "shoulder_span_x",
               "leg_length", "hip_span_x", "thigh_delta_x", "thigh_delta_y", "torso_height", "hip_span_y"]

if sys.platform == "win32":
    boot_tick_ms = ctypes.windll.kernel32.GetTickCount64
    boot_tick_ms.argtypes = []
    boot_tick_ms.restype = ctypes.c_uint64
else:
    def boot_tick_ms():
        clock = getattr(time, "CLOCK_BOOTTIME", time.CLOCK_MONOTONIC)
        return time.clock_gettime_ns(clock) // 1_000_000


def numbers(values):
    return [float(v) if math.isfinite(v) else None for v in values]


def json_scalar(value):
    if isinstance(value, np.bool_):
        return bool(value)
    if isinstance(value, np.integer):
        return int(value)
    if isinstance(value, np.floating):
        return float(value)
    raise TypeError(f"Unsupported playtest value: {type(value).__name__}")


class PlaytestLog:
    def __init__(self, directory):
        self.directory = directory
        self.file = None
        self.path = None
        self.error = None

    def _failed(self, error):
        self.error = str(error)
        print(f"Playtest logging stopped: {error}", flush=True)
        if self.file is not None:
            try:
                self.file.close()
            except OSError:
                pass
            self.file = None

    def _write(self, row):
        try:
            self.file.write(json.dumps(row, allow_nan=False, separators=(",", ":"), default=json_scalar) + "\n")
            now = time.perf_counter()
            if now >= self.next_flush:
                self.file.flush()
                self.next_flush = now + 1.
        except (OSError, TypeError, ValueError, OverflowError) as error:
            self._failed(error)

    def arm(self, metadata):
        if self.directory is None or self.file is not None:
            return
        self.error = None
        utc = datetime.now(timezone.utc)
        self.path = self.directory / f"walk-{utc:%Y%m%dT%H%M%S%fZ}-{os.getpid()}.jsonl.gz"
        try:
            self.directory.mkdir(parents=True, exist_ok=True)
            self.file = gzip.open(self.path, "xt", compresslevel=1, encoding="utf-8")
        except OSError as error:
            self._failed(error)
            return
        self.start = time.perf_counter()
        self.next_flush = self.next_probe = self.start
        self.last_frame = None
        self.frames = self.skipped = 0
        self._write(dict(type="arm", schema=2, utc=utc.isoformat(), tick_ms=boot_tick_ms(),
                         monotonic_s=self.start, platform=sys.platform, landmarks=LANDMARKS,
                         arm_landmarks=["left_elbow", "left_wrist", "right_elbow", "right_wrist"],
                         point_columns=["x_px", "y_px", "confidence"], observation_columns=OBSERVATION,
                         **metadata))
        if self.file:
            print(f"Playtest log: {self.path.resolve()}", flush=True)

    def frame(self, frame_id, t, before, after, points, sample, gait, *, arms, **fields):
        now = time.perf_counter()
        skipped = 0 if self.last_frame is None else max(0, frame_id - self.last_frame - 1)
        self.last_frame = frame_id
        self.frames += 1
        self.skipped += skipped
        self._write(dict(type="frame", frame=frame_id, skipped=skipped, capture_s=t-self.start,
                         tick_ms=boot_tick_ms(), capture_to_log_ms=round((now-t)*1000, 3),
                         inference_ms=round((after-before)*1000, 3), read_to_pose_ms=round((after-t)*1000, 3),
                         points=[numbers(point) for point in points], arm_points=[numbers(point) for point in arms],
                         observation=None if sample is None else numbers(sample),
                         feet_planted=gait.contact.planted, shoe_travel_px=list(gait.contact.travel),
                         shoe_recent_travel_px=[shoe.recent_travel for shoe in gait.contact.shoes],
                         stop_gain=gait.contact.braking,
                         confirmed_shoe_side=gait.shoe_steps.last_side,
                         confirmed_step=gait.confirmed_step_at(t),
                         gait_reason=(gait.output_source if gait.output_source in ("planted_feet", "pivoting") else "walking"
                                      if gait.profile_cue or gait.output_source in ("first_step", "recent_foot_lift") else gait.reason),
                         cue=gait.output_source or gait.cue,
                         bilateral_reason=gait.reason, footfall_interval_s=gait.feet.interval,
                         since_footfall_s=None if gait.feet.last_edge is None else t-gait.feet.last_edge,
                         turned=None if gait.turned is None else bool(gait.turned),
                         leg_order=gait.side_order, scale=float(gait.scale), steps=gait.steps,
                         phase=gait.phase, goal=gait.goal, step_interval_s=gait.previous_interval,
                         since_edge_s=None if gait.last_edge is None else t-gait.last_edge,
                         activity=gait.motion.activity, rate=gait.motion.rate, **fields))

    def probe_due(self, now):
        if self.file is None or now < self.next_probe:
            return False
        self.next_probe = now + .5
        return True

    def end(self, reason):
        if self.file is None:
            return
        self._write(dict(type="end", tick_ms=boot_tick_ms(), reason=reason,
                         frames=self.frames, skipped=self.skipped))
        if self.file is not None:
            try:
                self.file.close()
            except OSError as error:
                self._failed(error)
            finally:
                self.file = None

    def __enter__(self):
        return self

    def __exit__(self, exc_type, exc, tb):
        self.end(exc_type.__name__ if exc_type is not None else "quit")
