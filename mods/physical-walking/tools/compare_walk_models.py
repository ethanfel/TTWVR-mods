"""Replay frames 60..179 of the Sports2D demo at each model's native resolution.
Run from the tracker root: python -m tools.compare_walk_models VIDEO MODEL ...
"""
import argparse
from collections import Counter
import json
from pathlib import Path
import tempfile
import time

import cv2
import numpy as np

from locomotion.gait import observation
from locomotion.model import ROOT
from locomotion.pose import INDICES
from tools.bench_pose import session

MODELS = {
    "rtmw-m": ("rtmw-m.onnx", 192, 256),
    "rtmw3d-x": ("rtmw3d-x.onnx", 288, 384),
    "sapiens2": ("pose_0.4b_fp32.onnx", 768, 1024),
}
# Meta's keypoints308.py places hips at 9/10 and heels at 17/20.
SAPIENS_LEGS = [9, 11, 13, 15, 17, 5, 10, 12, 14, 18, 20, 6]
MEAN = np.float32([123.675, 116.28, 103.53])
STD = np.float32([58.395, 57.12, 57.375])


def clip_frames(path):
    capture = cv2.VideoCapture(str(path))
    try:
        capture.set(cv2.CAP_PROP_POS_FRAMES, 60)
        for i in range(60, 180):
            ok, frame = capture.read()
            if not ok:
                raise ValueError(f"Missing sample frame {i}")
            yield i, frame
    finally:
        capture.release()


def prepare(frame, matrix, width, height):
    crop = cv2.warpAffine(frame, matrix, (width, height))
    rgb = cv2.cvtColor(crop, cv2.COLOR_BGR2RGB)
    return np.ascontiguousarray(((rgb-MEAN)/STD).transpose(2,0,1)[None])


def measure(path, model, provider):
    filename, width, height = MODELS[model]
    weight = str(ROOT / "models" / filename)
    engine = session(weight, provider, fixed_batch=model == "sapiens2")
    inp = engine.get_inputs()[0]
    print(model, "input:", inp.shape, "outputs:", [(v.name, v.shape) for v in engine.get_outputs()], flush=True)
    outputs = [v.name for v in engine.get_outputs()]
    if model == "rtmw3d-x":
        outputs = outputs[:2]  # The tracker consumes 2D only.
    elapsed = []
    usable = feet = 0
    foot_scores = []
    for i, frame in clip_frames(path):
        h, w = frame.shape[:2]
        cx, cy = (360 - 52*i/30)*w/320, 131*h/180
        scale = height/(98*h/180)
        matrix = np.float32([[scale, 0, width/2-cx*scale], [0, scale, height/2-cy*scale]])
        if i == 60:
            warmup = prepare(frame, matrix, width, height)
            for _ in range(4):
                engine.run(outputs, {inp.name: warmup})
        start = time.perf_counter()
        tensor = prepare(frame, matrix, width, height)
        result = engine.run(outputs, {inp.name: tensor})
        if model == "sapiens2":
            heat = result[0][0, SAPIENS_LEGS]
            _, hh, hw = heat.shape
            flat = heat.reshape(len(heat), -1)
            peaks = flat.argmax(1)
            x = (peaks % hw) * (width-1)/(hw-1)
            y = (peaks // hw) * (height-1)/(hh-1)
            confidence = flat[np.arange(len(flat)), peaks]
        else:
            sx, sy = [a[0, INDICES] for a in result[:2]]
            x, y = sx.argmax(1)/2, sy.argmax(1)/2
            confidence = np.minimum(sx.max(1), sy.max(1))
        joints = np.column_stack(((x-matrix[0,2])/scale, (y-matrix[1,2])/scale, confidence))
        elapsed.append((time.perf_counter()-start)*1000)
        if not np.isfinite(joints).all():
            raise ValueError("Nonfinite landmark")
        foot_conf = confidence[[3,4,9,10]]
        foot_scores.extend(foot_conf.tolist())
        feet += int(min(foot_conf) >= .35)
        usable += int(observation(joints, .35, allow_partial=True) is not None)
    del engine
    with tempfile.TemporaryDirectory() as temp:
        prof = session(weight, provider, Path(temp)/"profile", fixed_batch=model == "sapiens2")
        prof.run(outputs, {inp.name: tensor})
        events = json.loads(Path(prof.end_profiling()).read_text())
        del prof
    counts = Counter(e["args"]["provider"] for e in events
                     if e.get("cat") == "Node" and e.get("args", {}).get("provider"))
    if not counts[provider]:
        raise RuntimeError(f"No kernels on {provider}: {counts}")
    return dict(frames=len(elapsed), p50_ms=round(float(np.median(elapsed)),2),
                p95_ms=round(float(np.percentile(elapsed,95)),2),
                gait_observations=usable, both_toes_and_heels=feet,
                median_foot_confidence=round(float(np.median(foot_scores)),3), kernels=dict(counts))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("video", type=Path)
    parser.add_argument("models", choices=MODELS, nargs="+")
    parser.add_argument("--provider", default="DmlExecutionProvider")
    args = parser.parse_args()
    for model in args.models:
        print(model, json.dumps(measure(args.video, model, args.provider)), flush=True)


if __name__ == "__main__":
    main()
