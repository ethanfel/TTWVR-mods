"""Fetch the upstream export once. Runtime inference is offline."""
import argparse
import hashlib
from pathlib import Path
import shutil
import tempfile
import urllib.request
import zipfile

ROOT = Path(__file__).resolve().parents[1]
MODEL = ROOT / "models/rtmw-m.onnx"
URL = ("https://download.openmmlab.com/mmpose/v1/projects/rtmw/onnx_sdk/"
       "rtmw-dw-m-s_simcc-cocktail14_270e-256x192_20231122.zip")
ARCHIVE_SHA = "a5c2bcd897a654e99df2e04e2a24724aea79f668d4d2a44f9146063ddccc27a3"

RTMW3D = ROOT / "models/rtmw3d-x.onnx"
RTMW3D_URL = ("https://huggingface.co/Soykaf/RTMW3D-x/resolve/"
              "a4f0d54c52ee44ee4e1dda1936d714490c6234d2/onnx/"
              "rtmw3d-x_8xb64_cocktail14-384x288-b0a0eab7_20240626.onnx")
RTMW3D_SHA = "4a289c0e99d47eb595e99679d9d4a2d1def1b4241f9adcbafba44b9ff585ebcd"
POSE_MODELS = {"rtmw-m": MODEL, "rtmw3d-x": RTMW3D}


def install(name="rtmw-m"):
    if name not in POSE_MODELS:
        raise ValueError(f"Unknown pose model: {name}")
    if name == "rtmw3d-x":
        RTMW3D.parent.mkdir(exist_ok=True)
        with tempfile.TemporaryDirectory(dir=RTMW3D.parent) as directory:
            target = Path(directory) / "model.onnx"
            with urllib.request.urlopen(RTMW3D_URL, timeout=90) as source, target.open("wb") as dest:
                shutil.copyfileobj(source, dest)
            with target.open("rb") as stream:
                if hashlib.file_digest(stream, "sha256").hexdigest() != RTMW3D_SHA:
                    raise ValueError("Unexpected RTMW3D-X checksum")
            target.replace(RTMW3D)
        print(RTMW3D)
        return
    MODEL.parent.mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory(dir=MODEL.parent) as directory:
        archive = MODEL.parent / "rtmw-m.zip"
        if not archive.exists():
            archive = Path(directory) / "model.zip"
            with urllib.request.urlopen(URL, timeout=90) as source, archive.open("wb") as dest:
                shutil.copyfileobj(source, dest)
        with archive.open("rb") as stream:
            if hashlib.file_digest(stream, "sha256").hexdigest() != ARCHIVE_SHA:
                raise ValueError(f"Unexpected upstream archive checksum: {archive}")
        target = Path(directory) / "model.onnx"
        with zipfile.ZipFile(archive) as data, data.open("end2end.onnx") as source, target.open("wb") as dest:
            shutil.copyfileobj(source, dest)
        target.replace(MODEL)
    print(MODEL)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("model", nargs="?", default="rtmw-m", choices=POSE_MODELS)
    install(parser.parse_args().model)
