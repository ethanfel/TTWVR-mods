"""Compare the upstream pose exports on identical crops of the Sports2D walking clip.

Inputs are rtmw-m.zip, rtmpose-m-halpe26.zip, and sports2d-demo.mp4 in --data.
Clip source: github.com/davidpagnon/Sports2D at 8655261939bbded7d5cc23853bd47c4bd1c16c6c
(Sports2D/Demo/demo.mp4). Timing excludes video decoding and preprocessing.
"""
import argparse
import json
import platform
import tempfile
import time
import zipfile
from collections import Counter
from pathlib import Path

import cv2
import numpy as np
import onnxruntime as ort


def walking_crops(path):
    capture = cv2.VideoCapture(str(path))
    frames = []
    try:
        # Frames 60..179 follow the walker across the lower part of the sample.
        capture.set(cv2.CAP_PROP_POS_FRAMES, 60)
        for i in range(60, 180):
            ok, image = capture.read()
            if not ok:
                raise ValueError(f"Missing sample frame {i}")
            h, w = image.shape[:2]
            center = ((360 - 52 * i / 30) * w / 320, 131 * h / 180)
            scale = 256 / (98 * h / 180)
            matrix = np.float32([[scale, 0, 96 - center[0] * scale],
                                 [0, scale, 128 - center[1] * scale]])
            rgb = cv2.cvtColor(cv2.warpAffine(image, matrix, (192, 256)), cv2.COLOR_BGR2RGB)
            normalized = (rgb.astype(np.float32) - np.float32([123.675, 116.28, 103.53])) / np.float32([58.395, 57.12, 57.375])
            frames.append(np.ascontiguousarray(normalized.transpose(2, 0, 1)[None]))
    finally:
        capture.release()
    return frames


def session(model, provider, profile=None, *, fixed_batch=False):
    options = ort.SessionOptions()
    if fixed_batch:
        options.add_free_dimension_override_by_name("batch", 1)
    options.intra_op_num_threads = 3
    options.inter_op_num_threads = 1
    options.execution_mode = ort.ExecutionMode.ORT_SEQUENTIAL
    options.enable_mem_pattern = False
    options.log_severity_level = 3
    if profile:
        options.enable_profiling = True
        options.profile_file_prefix = str(profile)
    if provider not in ort.get_available_providers():
        raise RuntimeError(f"{provider} unavailable")
    engine = ort.InferenceSession(model, sess_options=options, providers=[provider])
    if engine.get_providers()[0] != provider:
        raise RuntimeError(f"ORT fell back: {engine.get_providers()}")
    return engine


def benchmark(model, frames, provider):
    engine = session(model, provider)
    name = engine.get_inputs()[0].name
    for i in range(15):
        engine.run(None, {name: frames[i]})
    times, pose = [], []
    for frame in frames:
        start = time.perf_counter()
        sx, sy = engine.run(None, {name: frame})
        times.append((time.perf_counter() - start) * 1000)
        if not np.isfinite(sx).all() or not np.isfinite(sy).all():
            raise ValueError("Invalid output")
        pose.append(np.stack([sx[0, :17].argmax(1), sy[0, :17].argmax(1)], axis=-1) / 2)
    del engine
    with tempfile.TemporaryDirectory() as directory:
        instrumented = session(model, provider, Path(directory) / "profile")
        instrumented.run(None, {name: frames[0]})
        profile = json.loads(Path(instrumented.end_profiling()).read_text())
    nodes = Counter(e["args"]["provider"] for e in profile if e.get("cat") == "Node" and e.get("args", {}).get("provider"))
    if not nodes[provider]:
        raise RuntimeError(f"No executed kernels for {provider}: {nodes}")
    return dict(p50_ms=round(float(np.median(times)), 2),
                p95_ms=round(float(np.percentile(times, 95)), 2), kernels=dict(nodes)), np.asarray(pose)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--data", type=Path, default=Path("."))
    parser.add_argument("--report", type=Path, required=True)
    parser.add_argument("--gpu", action="store_true")
    args = parser.parse_args()
    frames = walking_crops(args.data / "sports2d-demo.mp4")
    results = {}
    for model_name in ("rtmpose-m-halpe26", "rtmw-m"):
        with zipfile.ZipFile(args.data / (model_name + ".zip")) as archive:
            model = archive.read(next(f for f in archive.namelist() if Path(f).name == "end2end.onnx"))
        results[model_name] = {}
        cpu, cpu_pose = benchmark(model, frames, "CPUExecutionProvider")
        results[model_name]["CPU"] = cpu
        if args.gpu:
            gpu, gpu_pose = benchmark(model, frames, "DmlExecutionProvider")
            gpu["body_keypoint_delta_p95_input_pixels_vs_cpu"] = round(float(
                np.percentile(np.linalg.norm(gpu_pose - cpu_pose, axis=-1), 95)), 2)
            results[model_name]["DirectML"] = gpu
        print(model_name, results[model_name], flush=True)
    args.report.write_text(json.dumps(dict(system=platform.platform(), runtime=ort.__version__,
                                          frames=len(frames), results=results), indent=2) + "\n")


if __name__ == "__main__":
    main()
