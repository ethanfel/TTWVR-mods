"""Windows walking-mode selector and independent OpenXR test launcher."""
import argparse
import configparser
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import time
import tkinter as tk
from tkinter import messagebox, ttk

ROOT = Path(__file__).resolve().parents[1]
MODES = ("Original", "Physical", "Webcam", "Combined")


def preference():
    return Path(os.environ["LOCALAPPDATA"]) / "WebcamWalk" / "walking.ini"


def selected_mode():
    config = configparser.ConfigParser()
    config.read(preference(), encoding="ascii")
    mode = config.get("Walking", "Mode", fallback="Original")
    return mode if mode in MODES else "Original"


def save_mode(mode):
    if mode not in MODES:
        raise ValueError("Unknown walking mode")
    target = preference()
    target.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.NamedTemporaryFile("w", dir=target.parent, delete=False, encoding="ascii") as f:
        f.write(f"[Walking]\nMode={mode}\n")
    os.replace(f.name, target)


def ensure_original_settings():
    target = preference().with_name("original-walking.ini")
    if target.exists():
        return
    template = (ROOT / "bridge" / target.name).read_bytes()
    target.parent.mkdir(parents=True, exist_ok=True)
    try:
        with target.open("xb") as output:
            output.write(template)
    except FileExistsError:
        pass


def tracker(test=False, stop=None, send=True):
    args = [sys.executable, "-u", "-m", "locomotion.live", "--pose-model", "rtmw3d-x",
            "--camera-name", "Elgato Facecam Neo", "--calibration-trace", "build/benchmark/last-calibration.json"]
    if test:
        args.extend(["--physical-test", "--stop-file", str(stop), "--playtest-log", "recordings/physical-camera"])
    elif send:
        args.extend(["--send", "--playtest-log", "recordings/playtests"])
    return args


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--test-only", action="store_true")
    args = parser.parse_args()
    root = tk.Tk()
    root.title("Physical Walking Test" if args.test_only else "Webcam Walk")
    root.minsize(540, 300)
    style = ttk.Style(root)
    style.configure("TButton", padding=(14, 10))
    frame = ttk.Frame(root, padding=20)
    frame.pack(fill="both", expand=True)
    saved = selected_mode()
    mode = tk.StringVar(value="Physical" if args.test_only and saved == "Webcam" else saved)
    status = tk.StringVar(value="Connect your headset with Virtual Desktop before starting the test.")
    choices = ("Physical", "Combined", "Original") if args.test_only else MODES
    choices_box = ttk.Frame(frame)
    choices_box.pack(fill="x", pady=8)
    for item in choices:
        label = "Original (stick)" if item == "Original" else item
        ttk.Radiobutton(choices_box, text=label, value=item, variable=mode, padding=8).pack(side="left")
    ttk.Label(frame, textvariable=status, wraplength=490).pack(fill="x", pady=(4, 14))
    lab = camera = None
    scratch = None
    closing = False
    stopping = None

    def start(args, name):
        path = ROOT / "build" / name
        path.parent.mkdir(exist_ok=True)
        with path.open("w", encoding="utf-8") as log:
            return subprocess.Popen(args, cwd=ROOT, stdout=log, stderr=subprocess.STDOUT,
                                    creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0))

    def stop():
        nonlocal stopping
        if scratch and stopping is None:
            Path(scratch.name, "stop").touch()
            stopping = time.monotonic()
            status.set("Closing the test and saving the recording...")

    def launch_test():
        nonlocal lab, camera, scratch, stopping
        if lab or camera:
            return
        selected = mode.get()
        try:
            if selected == "Webcam":
                start(tracker(send=False), "webcam-preview.log")
                status.set("Camera preview opened.")
                return
            exe = ROOT / "build/ttwvr/PhysicalWalkingTest.exe"
            if not exe.is_file():
                raise FileNotFoundError(exe)
            scratch = tempfile.TemporaryDirectory(prefix="webcam-walk-lab-")
            stopfile = Path(scratch.name, "stop")
            command = [str(exe), "--stop-file", str(stopfile)]
            if selected == "Original":
                ensure_original_settings()
                command.append("--original")
            if selected == "Physical":
                command.append("--physical")
            if selected == "Combined":
                command.append("--combined")
                camera = start(tracker(test=True, stop=stopfile), "physical-camera.log")
            lab = start(command, "physical-test.log")
            stopping = None
            status.set("March in the headset. Use Stop test here or press Esc on the PC to finish.")
        except OSError as err:
            stop()
            messagebox.showerror("Physical Walking Test", str(err))

    def use_game():
        if lab or camera:
            return
        chosen = mode.get()
        try:
            if chosen == "Original":
                ensure_original_settings()
            if chosen in ("Webcam", "Combined"):
                start(tracker(), "tracker-rtmw3d-x.log")
            save_mode(chosen)
        except OSError as err:
            messagebox.showerror("Webcam Walk", str(err))
            return
        if chosen == "Original":
            status.set("Original selected. March and point the left stick to move. Center it to stop.")
        elif chosen == "Physical":
            status.set("Physical selected. Load a Fallout save and stand still briefly, then march.")
        else:
            root.destroy()

    def close():
        nonlocal closing
        closing = True
        if lab or camera:
            stop()
        else:
            root.destroy()

    def poll():
        nonlocal lab, camera, scratch, stopping
        if lab and lab.poll() is not None:
            rc = lab.returncode
            lab = None
            stop()
            if rc:
                status.set((ROOT / "build/physical-test.log").read_text(errors="replace")[-550:].strip())
            else:
                status.set("Test finished. Your trace is in recordings/physical.")
        if camera and camera.poll() is not None:
            if camera.returncode and lab:
                status.set("RTMW3D stopped. See build/physical-camera.log. The headset meter is still live.")
            camera = None
        if stopping is not None and time.monotonic()-stopping > 6:
            for proc in (lab, camera):
                if proc and proc.poll() is None:
                    proc.terminate()
        if not (lab or camera) and scratch:
            scratch.cleanup()
            scratch = stopping = None
        if closing and not (lab or camera):
            root.destroy()
            return
        root.after(200, poll)

    if not args.test_only:
        ttk.Button(frame, text="Use in Fallout", command=use_game).pack(fill="x", pady=3)
    ttk.Button(frame, text="Start headset test", command=launch_test).pack(fill="x", pady=3)
    ttk.Button(frame, text="Stop test", command=stop).pack(fill="x", pady=3)
    root.protocol("WM_DELETE_WINDOW", close)
    root.after(200, poll)
    root.mainloop()


if __name__ == "__main__":
    main()
