"""Interactive single-player calibration and live preview; output is opt-in."""
import argparse
from contextlib import ExitStack
from dataclasses import asdict
import json
from pathlib import Path
import time
import sys
from statistics import median
import textwrap
import tomllib

import cv2
import numpy as np

from .avatar import AvatarSource, stride_state
from .camera import Camera, initial_player_box, upright_frame
from .trip import read_trip, trip_path
from .controls import TrackerControls
from .diagnostics import PlaytestLog
from .gait import Calibration, Gait, observation
from .guidance import GuidedCalibration, PromptPlayer, VisibilityTimeout
from .model import ROOT, POSE_MODELS
from .output import Sender, TTL
from .pose import EDGES, INDICES, Estimator, PlayerFraming, visibility_issue
from .relay import TunnelSender
from .rack import Alignment, MAP, RackMap, RackWatch, RackRetry, hands_up_to_retry
from .rack_preview import load_rack_setup

RACK_CUES = {
    "place": ("rack_corner","Mark the wall-side post with the matching controller."),
    "tracking": ("rack_controllers","Waiting for tracked controllers and their grips."),
    "done": ("rack_ready","Rack aligned. Check the posts in passthrough."),
    "top_bar": ("rack_top_bar","Release both grips. In passthrough, mark a clearance line just below the ends of the overhead bar."),
    "bar_done": ("rack_ready","Rack and measured overhead bar aligned. Verify the steel in passthrough."),
    "bar_unsaved": ("rack_top_unsaved","Overhead bar marked for this session. Could not save its position."),
    "rear_post": ("rack_rear_post","Stack the controllers beside the rear center post, release both grips, then hold both for one second."),
    "parts_done": ("rack_ready","Rack, top bar and rear upright aligned. Verify their positions in passthrough."),
    "rear_done": ("rack_ready","Rack and rear upright aligned. Verify their positions in passthrough."),
    "rear_unsaved": ("rack_unsaved","Rear upright marked for this session. Could not save its position."),
    "back": ("rack_back_pair","Hold both grips at the inside corners of the two posts by the back wall."),
    "front": ("rack_front_pair","Back edge marked. Release, turn around and mark the two front posts."),
    "quick": ("rack_quick_pair","Mark both back posts to place the saved footprint."),
    "back_retry": ("rack_back_retry","Release. From inside the rack, mark the two separate back posts again."),
    "front_retry": ("rack_front_retry","Rear edge kept. Release, then mark both posts at the opposite end."),
    "quick_retry": ("rack_quick_retry","The spacing differs from the saved rear width. Release and mark both posts."),
    "unsaved": ("rack_unsaved","Rack aligned for this session. Could not save the dimensions to the INI."),
}


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--settings", type=Path, default=ROOT/"settings.toml")
    parser.add_argument("--pose-model", choices=POSE_MODELS, help="override [pose].model for this run")
    parser.add_argument("--calibration", type=Path, default=ROOT/"calibration.json")
    output = parser.add_mutually_exclusive_group()
    output.add_argument("--tunnel", action="store_true", help="send to a Windows game host over an SSH loopback forward")
    output.add_argument("--send", action="store_true", help="enable local TTWVR output after arming")
    parser.add_argument("--stop-file", type=Path, help=argparse.SUPPRESS)
    parser.add_argument("--physical-test", action="store_true", help="arm a calibrated camera for the standalone tester on loopback port 37946")
    parser.add_argument("--rotate", type=int, choices=(0, 90, 180, 270), help="clockwise correction for camera mounting angle")
    parser.add_argument("--camera-name", help="wait for this Windows DirectShow camera by name")
    parser.add_argument("--calibration-trace", type=Path, help="keep the latest calibration landmark trace for offline replay")
    parser.add_argument("--playtest-log", type=Path, metavar="DIR", help="save a detailed local trace for each armed walking session")
    parser.add_argument("--record", type=Path, help="create a landmark JSONL file")
    args = parser.parse_args()
    with args.settings.open("rb") as f:
        config = tomllib.load(f)
    def stopping():
        return args.stop_file is not None and args.stop_file.exists()
    pc, cc, gc = config["pose"], config["camera"], config["gait"]
    model = args.pose_model or pc.get("model", "rtmw-m")
    if model not in POSE_MODELS:
        parser.error(f"unknown pose model {model!r}")
    pc["model"] = model
    if args.physical_test:
        if args.send or args.tunnel:
            parser.error("the isolated physical tester has its own output port")
        args.send = True
        config["output"]["port"] = 37946
    base_calibration = args.calibration
    if model != "rtmw-m":
        def model_path(path):
            return path.with_name(f"{path.stem}-{model}{path.suffix}")
        args.calibration = model_path(base_calibration)
        if args.calibration_trace:
            args.calibration_trace = model_path(args.calibration_trace)
    idle_timeout = float(pc.get("idle_timeout_seconds", 60))
    if not np.isfinite(idle_timeout) or idle_timeout < 0:
        parser.error("pose.idle_timeout_seconds must be zero or a positive number")
    def detector(cal):
        return Gait(cal, gc["max_axis"], gc["stop_seconds"])
    profile = [cc[k] for k in ("device", "width", "height", "roi")]
    saved = None
    if args.calibration.exists():
        candidate = json.loads(args.calibration.read_text())
        if candidate["camera"] == profile:
            saved = candidate
    framing_profile = saved
    if framing_profile is None and model != "rtmw-m" and base_calibration.exists():
        base = json.loads(base_calibration.read_text())
        if base["camera"] == profile:
            framing_profile = base
    rotation = args.rotate if args.rotate is not None else (framing_profile or {}).get("rotation", 0)

    def tracking_setup(angle):
        default_box = initial_player_box(cc, angle)
        if saved is not None and saved.get("rotation", 0) == angle:
            return detector(Calibration(**saved["gait"])), saved.get("player_box", default_box)
        if framing_profile and framing_profile.get("rotation", 0) == angle:
            return None, framing_profile.get("player_box", default_box)
        return None, default_box

    gait, roi = tracking_setup(rotation)
    framing = PlayerFraming(roi)
    game_config = ROOT / "build/avatar/game.json"
    trip_file = trip_path(game_config)
    next_trip_read, trip = 0., None
    rack_ini = args.settings.parent / config.get("rack", {}).get("game_ini", "rack-preview.ini")
    rack_mode, rack_preview = load_rack_setup(rack_ini) if rack_ini.is_file() and not args.physical_test else (None, None)
    controller_rack = rack_mode in (1, 2)
    controls = TrackerControls()
    window = "Webcam locomotion"
    with ExitStack() as resources:
        private_preview = config.get("avatar", {}).get("enabled", False) or args.physical_test
        avatar = preview_gait = None
        if private_preview and not args.physical_test:
            try:
                avatar = AvatarSource(game_config=game_config)
                resources.callback(avatar.close)
                print("Avatar browser source: http://127.0.0.1:37943/", flush=True)
            except OSError as error:
                print(f"Avatar unavailable: {error}", flush=True)
        cv2.namedWindow(window, cv2.WINDOW_AUTOSIZE)
        resources.callback(cv2.destroyAllWindows)
        cv2.setMouseCallback(window, controls.mouse)
        startup = np.zeros((132, 480, 3), dtype=np.uint8)
        controls.draw(startup, calibrating=False, calibrated=False, armed=False, starting=True,
                      rack=not args.physical_test and not args.tunnel and (controller_rack or MAP.is_file()))
        message = f"Waiting for {args.camera_name}" if args.camera_name else "Starting camera"
        cv2.putText(startup, message, (12,110), cv2.FONT_HERSHEY_SIMPLEX, .65, (245,245,245), 1, cv2.LINE_AA)
        cv2.imshow(window, startup)
        active_camera = dict(cc)
        if args.camera_name:
            if sys.platform != "win32":
                parser.error("--camera-name selects a Windows DirectShow device")
            from cv2_enumerate_cameras import enumerate_cameras
            def select_named_camera():
                for device in enumerate_cameras(cv2.CAP_DSHOW):
                    if device.name.casefold() == args.camera_name.casefold():
                        active_camera["device"] = device.index
                        return True
                return False

            print(f"Waiting for camera: {args.camera_name}", flush=True)
            next_check = 0.
            while True:
                _, action = controls.poll(window, 25)
                if action == "quit" or stopping():
                    return
                now = time.perf_counter()
                if now >= next_check:
                    if select_named_camera():
                        print(f"Capture device: {args.camera_name} (DirectShow {active_camera['device']})", flush=True)
                        break
                    next_check = now+2.
        capture = resources.enter_context(ExitStack())

        def open_tracking():
            cam = Camera(active_camera)
            capture.callback(cam.close)
            return cam, Estimator(pc)

        camera, estimator = open_tracking()
        print(f"Pose model: {model}; provider: {estimator.provider}; rotation: {rotation}; calibrated: {gait is not None}", flush=True)
        voice = PromptPlayer()
        resources.callback(voice.stop)
        record = resources.enter_context(args.record.open("x", encoding="utf-8")) if args.record else None
        sender = TunnelSender() if args.tunnel else Sender(config["output"]["port"] if args.send else None)
        resources.callback(sender.close)
        playtest = resources.enter_context(PlaytestLog(args.playtest_log))
        route = "tunnel" if args.tunnel else "local_udp" if args.send else "preview"
        armed, guide, seen = False, None, -1
        arm_test = args.physical_test and gait is not None
        start = time.perf_counter()
        active_start = last_seen_at = start
        deadline = start + 5
        count = 0
        timing = []
        note = "R/L rotate camera | Esc quit"
        floor = alignment = watch = None
        retry_at = next_map_check = 0.
        failed_room = None
        retry_gesture = RackRetry()
        prompted_room = confirmed_room = None
        corner_prompt = None
        corner_hint_at = 0.
        rack_requested = False
        if not args.physical_test and (args.send or (not args.tunnel and (rack_mode is not None or MAP.is_file()))):
            watch = RackWatch()
            resources.callback(watch.close)
        if watch or rack_preview:
            try:
                if MAP.is_file():
                    floor = RackMap(json.loads(MAP.read_text()))
            except (OSError, ValueError, KeyError, cv2.error) as error:
                print(f"Rack map unavailable: {error}", flush=True)
        def cancel_alignment():
            nonlocal alignment
            if alignment is not None:
                alignment.close()
                alignment = None
        resources.callback(cancel_alignment)
        trace = None
        while True:
            key, action = controls.poll(window)
            if action == "quit" or stopping():
                break
            if arm_test:
                arm_test = False
                if action is None:
                    action = "arm"
            if key in (ord("c"), ord("C")):
                action = "calibrate"
            elif key == 32:
                action = "disarm" if armed else "arm"
            now = time.perf_counter()
            if action or key in (ord("r"), ord("R"), ord("l"), ord("L")):
                last_seen_at = now
            absent = idle_timeout > 0 and now - last_seen_at >= idle_timeout
            if key in (ord("p"), ord("P")) or (absent and guide is None and alignment is None):
                sender.send(0., now)
                playtest.end("idle")
                armed, guide, trace, preview_gait = False, None, None, None
                if gait:
                    gait.reset()
                cancel_alignment()
                rack_requested = False
                voice.stop()
                if avatar:
                    avatar.pause()
                capture.close()
                camera = estimator = None
                print("Tracker idle: camera closed and pose model released.", flush=True)
                status = "Tracking paused"
                if args.physical_test:
                    return
                while wake := controls.wait_for_resume(window, status, rack=bool(watch and (controller_rack or floor or watch.corner_state))):
                    try:
                        if args.camera_name and not select_named_camera():
                            raise OSError(f"{args.camera_name} is disconnected")
                        camera, estimator = open_tracking()
                    except (OSError, RuntimeError, cv2.error) as error:
                        capture.close()
                        print(f"Could not resume tracking: {error}", flush=True)
                        status = "Could not start tracking. Click Resume to retry."
                        continue
                    break
                else:
                    return
                framing = PlayerFraming(roi)
                active_start = last_seen_at = time.perf_counter()
                deadline = active_start + 5
                count, seen, timing = 0, -1, []
                corner_prompt = None
                note = "Tracking resumed."
                print(note, flush=True)
                if wake != "rack":
                    continue
                action, key = "rack", 255
            if action == "calibrate" or key in (ord("r"),ord("R"),ord("l"),ord("L")):
                cancel_alignment()
            if action in ("arm", "calibrate") or key in (ord("r"),ord("R"),ord("l"),ord("L")):
                rack_requested = False
            if action in ("top_bar","rear_post") and not armed and guide is None and watch:
                watch.request_corner(time.perf_counter(), part=action)
            if action == "rack" and not armed and guide is None:
                cancel_alignment()
                failed_room = None
                if watch and (controller_rack or watch.corner_state):
                    rack_requested = True
                    note = "Align rack: load a Fallout VR save for controller placement."
                elif floor and watch:
                    alignment = Alignment(floor,time.perf_counter())
            if key in (ord("r"), ord("R"), ord("l"), ord("L")):
                playtest.end("camera_rotated")
                armed, guide = False, None
                sender.send(0., time.perf_counter())
                voice.stop()
                rotation = (rotation + (90 if key in (ord("r"), ord("R")) else -90)) % 360
                gait, roi = tracking_setup(rotation)
                framing = PlayerFraming(roi)
                note = f"Camera rotated {rotation} degrees."
            if action == "calibrate" and guide is None:
                playtest.end("calibration")
                armed = False
                now = time.perf_counter()
                sender.send(0., now)
                print("Calibration countdown started (10 seconds).", flush=True)
                voice.stop()
                try:
                    voice.check()
                    trace = [[], [], []] if args.calibration_trace else None
                    guide = GuidedCalibration(now, voice.play)
                except OSError as error:
                    note = str(error)
            if action in ("arm", "disarm") and gait is not None and guide is None:
                armed = action == "arm"
                gait.reset()
                sender.send(0., time.perf_counter())
                if armed and args.playtest_log:
                    playtest.arm(dict(camera=active_camera, camera_name=args.camera_name, rotation=rotation,
                                      provider=estimator.provider, pose_settings=pc, gait_settings=gc,
                                      calibration=asdict(gait.c), initial_crop=framing.box, route=route,
                                      max_age_s=TTL, port=config["output"]["port"] if args.send else None))
                elif not armed:
                    playtest.end("disarmed")
            item = camera.latest
            now = time.perf_counter()
            if camera.failure:
                raise OSError(camera.failure)
            if not item or seen == item[3]:
                if now > deadline:
                    raise OSError("Camera stopped delivering frames")
                time.sleep(.002)
                continue
            t, image, capture_fps, seen = item
            deadline = now+1
            before = time.perf_counter()
            image = upright_frame(image, rotation)
            box = framing.box
            if avatar:
                landmarks = estimator.estimate(image, box, include_arms=True, include_head=True)
            else:
                landmarks = estimator.estimate(image, box, include_arms=playtest.file is not None or failed_room is not None)
            arms = landmarks[len(INDICES):len(INDICES)+4]
            points = landmarks[:len(INDICES)]
            after = time.perf_counter()
            fresh = after-t < TTL
            sample = observation(points, pc["min_score"], allow_partial=gait is not None and guide is None) if fresh else None
            issue, detail = ("", "") if sample is not None else visibility_issue(points, pc["min_score"], after-t >= TTL)
            measured = sample
            tracked = framing.advance(t, points if fresh else None, image.shape, pc["min_score"], sample)
            if (fresh and framing.tracking) or guide is not None or alignment is not None:
                last_seen_at = after
            if sample is not None and not tracked:
                sample = None
                issue, detail = "body", "Finding player"
            if record:
                record.write(json.dumps({"t": t-start, "points": points, "age_ms": round(1000*(after-t),2)})+"\n")
            if guide is not None:
                try:
                    voice.check()
                    previous_stage = guide.stage
                    finished = guide.update(t, sample, issue)
                    if trace is not None and previous_stage >= 0 and sample is not None:
                        frames = guide.phases[previous_stage]
                        if frames and frames[-1][0] == t:
                            trace[previous_stage].append([t, points])
                    if finished:
                        if trace is not None:
                            try:
                                destination = args.calibration_trace
                                temporary = destination.with_suffix(".tmp")
                                temporary.write_text(json.dumps({"camera": profile, "rotation": rotation,
                                    "player_box": box, "phases": trace}, separators=(",", ":")))
                                temporary.replace(destination)
                            except OSError as error:
                                print(f"Could not write calibration trace: {error}", flush=True)
                            trace = None
                        print(f"Calibration tracked frames (still, slow, normal): {[len(f) for f in guide.phases]}", flush=True)
                        try:
                            cal = Calibration.fit(guide.phases, gc["dead_zone"])
                            tmp = args.calibration.with_suffix(".tmp")
                            candidate = {"camera": profile, "rotation": rotation, "player_box": box, "gait": asdict(cal)}
                            tmp.write_text(json.dumps(candidate, indent=2))
                            tmp.replace(args.calibration)
                            saved = candidate
                        except (ValueError, OSError) as error:
                            note = str(error)
                            print(note, flush=True)
                            voice.play("failed")
                        else:
                            gait = detector(cal)
                            print(f"Calibration accepted: threshold={cal.threshold:.3f} slow={cal.slow_interval:.2f}s normal={cal.normal_interval:.2f}s", flush=True)
                            note = "Calibration complete."
                            voice.play("done")
                        guide = None
                    else:
                        note = guide.note
                except VisibilityTimeout as error:
                    print(f"Calibration stopped: {error} {detail}", flush=True)
                    note = str(error)
                    guide = None
                    voice.play("failed_visibility")
                except (OSError, RuntimeError) as error:
                    guide = None
                    voice.stop()
                    note = str(error)
            tracked_points = points if fresh and framing.tracking else None
            rack_now = time.perf_counter()
            generation = watch.poll(rack_now) if watch else None
            corner = watch.corner_state if watch and watch.corner_state and rack_now < watch.expires else None
            if rack_requested and corner:
                watch.request_corner(rack_now)
                corner_prompt = None
                rack_requested = False
            if corner and alignment:
                cancel_alignment()
            if corner and rack_now < watch.expires and guide is None:
                cue, note = RACK_CUES[corner]
                stage = (watch.generation, corner)
                if stage != corner_prompt:
                    corner_prompt = stage
                    corner_hint_at = rack_now+14.
                    print(f"Rack {corner}: {note}", flush=True)
                elif corner not in ("done","unsaved","bar_done","bar_unsaved","parts_done","rear_done","rear_unsaved") and rack_now >= corner_hint_at:
                    corner_hint_at = float("inf")
                    if corner == "place":
                        cue = "rack_corner_hint"
                else:
                    cue = None
                if cue:
                    try:
                        voice.play(cue)
                    except (RuntimeError,OSError) as error:
                        print(f"Rack audio: {error}", flush=True)
            if (floor and alignment is None and rack_now >= next_map_check and rotation == floor.rotation
                    and (rack_preview or (not corner and (confirmed_room is None or generation)))):
                floor.matches(image, rotation)
                next_map_check = rack_now + .7
            if generation and failed_room and failed_room != generation:
                failed_room = None
            if failed_room and generation == failed_room and guide is None:
                raised = hands_up_to_retry(tracked_points, arms, pc["min_score"])
                if retry_gesture.update(rack_now, raised):
                    failed_room = prompted_room = None
                    retry_at = 0.
            if alignment and alignment.generation is not None and generation and alignment.generation != generation:
                cancel_alignment()
                note = "Waiting for the VR room."
            if (floor and generation and generation not in (confirmed_room, failed_room) and alignment is None
                    and guide is None and rack_now >= retry_at and rotation == floor.rotation):
                try:
                    if prompted_room != generation:
                        voice.play("rack_face")
                        prompted_room = generation
                        print(f"Rack alignment requested for room {generation}.", flush=True)
                    alignment = Alignment(floor, rack_now, generation)
                except (RuntimeError, OSError) as error:
                    retry_at = rack_now + 30.
                    note = f"Rack voice guidance unavailable: {error}"
                    print(note, flush=True)
            if alignment:
                try:
                    done, note = alignment.update(time.perf_counter(), t, image, rotation,
                                                  tracked_points, pc["min_score"],
                                                  room_available=alignment.generation is None or generation == alignment.generation)
                    if not done and not alignment.hinted and rack_now >= alignment.ready+4:
                        alignment.hinted = True
                        print(f"Rack waiting: {alignment.reason}; checks={alignment.counts}", flush=True)
                        try:
                            voice.play("rack_hint_" + alignment.reason)
                        except (RuntimeError, OSError) as error:
                            print(f"Rack audio: {error}", flush=True)
                except OSError as error:
                    done, note = True, f"Rack connection: {error}"
                if done:
                    if alignment.confirmed:
                        confirmed_room = alignment.generation or generation
                    else:
                        failed_room = alignment.generation or generation
                        retry_gesture = RackRetry()
                    retry_at = rack_now + (2.1 if alignment.confirmed else 1.)
                    print(f"Rack result: reason={alignment.reason} checks={alignment.counts}", flush=True)
                    try:
                        voice.play("rack_ready" if alignment.confirmed else ("rack_stopped" if failed_room else "rack_no_room"))
                    except (RuntimeError, OSError) as error:
                        print(f"Rack audio: {error}", flush=True)
                    print(note, flush=True)
                    cancel_alignment()
            requested = gait.update_from_pose(t, sample, tracked_points, pc["min_score"]) if armed and gait else 0.
            step = bool(requested and gait.confirmed_step_at(t))
            if armed and gait and args.send:
                if (tracked_points is None or not fresh or gait.pivot.started is not None or
                        (gait.contact.planted and all(v is not None for v in gait.contact.travel))):
                    evidence = 1  # Lost player, stationary pivot, or both shoes planted.
                elif sample is None or gait.contact.braking < .85 or gait.output_source == "first_step":
                    evidence = 2  # Brief uncertain interval; never establishes camera pace.
                else:
                    evidence = 3
                value = sender.send(requested, t, step=step, evidence=evidence)
            else:
                value = sender.send(requested, t, step=step)
            if avatar:
                stride = None
                if gait is not None and guide is None:
                    if armed:
                        preview_gait = None
                        stride = stride_state(gait, t, requested)
                    else:
                        if preview_gait is None or preview_gait.c is not gait.c:
                            preview_gait = detector(gait.c)
                        speed = preview_gait.update_from_pose(t, sample, tracked_points, pc["min_score"])
                        stride = stride_state(preview_gait, t, speed)
                else:
                    preview_gait = None
                avatar.update(landmarks if tracked_points is not None else None, pc["min_score"], stride)
            if playtest.file is not None:
                if args.send and playtest.probe_due(after):
                    sender.request_diagnostics()
                playtest.frame(seen, t, before, after, points, measured, gait, arms=arms,
                               image_wh=[image.shape[1], image.shape[0]], capture_fps=capture_fps,
                               crop=box, next_crop=framing.box, fresh=fresh, tracking=framing.tracking,
                               accepted=bool(tracked), issue=issue, detail=detail, requested=requested,
                               output=value, tunnel_connected=sender.connected if args.tunnel else None)
            preview = np.zeros_like(image) if private_preview else image.copy()
            h,w = preview.shape[:2]
            map_fits = floor and floor.rotation == rotation and floor.size == [w,h]
            registered_floor = floor if map_fits and time.monotonic()-floor.last_verified <= 1.5 else None
            if map_fits and (alignment or (rack_preview and registered_floor)):
                cv2.polylines(preview, [floor.corners.astype(np.int32)], True, (170,210,170), 2)
                cv2.drawMarker(preview, floor.center_px, (170,210,170), cv2.MARKER_CROSS, 20, 2)
            x,y,rw,rh=box
            cv2.rectangle(preview,(int(x*w),int(y*h)),(int((x+rw)*w),int((y+rh)*h)),(180,150,80),2)
            for i,j in EDGES:
                a,b=points[i],points[j]
                if min(a[2],b[2]) >= pc["min_score"]:
                    cv2.line(preview,(int(a[0]),int(a[1])),(int(b[0]),int(b[1])),(50,240,140),3)
            if h > w:
                # Fit the entire portrait preview on a typical desktop while
                # keeping camera inference and landmarks at native resolution.
                preview = cv2.resize(preview, (round(w*720/h),720), interpolation=cv2.INTER_AREA)
            if rack_preview:
                rack_preview.draw(preview, registered_floor, tracked_points, pc["min_score"])
            count+=1
            if timing is not None and after-active_start >= 1.:
                timing.append((after, (after-before)*1000, (after-t)*1000))
                if after-timing[0][0] >= 3.:
                    processed = (len(timing)-1)/(after-timing[0][0])
                    print(f"Live camera {w}x{h} upright, {capture_fps:.1f} fps; processed {processed:.1f} fps; "
                          f"median pose {median(row[1] for row in timing):.1f} ms; "
                          f"median camera-read to pose {median(row[2] for row in timing):.1f} ms", flush=True)
                    timing = None
            output_state = ("SSH connected" if sender.connected else "SSH disconnected") if args.tunnel else (
                "TEST LANE" if args.physical_test else "TTWVR" if args.send else "PREVIEW")
            legs = "visible" if sample is not None else "lost"
            if sample is not None and not np.isfinite(sample[0]):
                legs = "knees tracked"
            elif sample is not None and not np.isfinite(sample[6]):
                legs = "feet tracked"
            elif fresh and sample is None and framing.tracking:
                legs = "partly visible"
            if armed and gait and gait.profile_cue:
                legs = {"left_leg_lift": "left leg stepping", "right_leg_lift": "right leg stepping",
                        "alternating_feet": "alternating feet", "shoe_step_pair": "alternating shoes"}[gait.profile_cue]
            lines=[note, f"{'ARMED' if armed else 'DISARMED'} | {output_state} | forward {value:.2f} | steps {gait.steps if gait else 0}",
                   f"camera {capture_fps:.0f} fps | inference {(after-before)*1000:.1f} ms | processing {count/max(.001,after-active_start):.0f} fps | legs {legs}"]
            if after >= next_trip_read:
                trip = read_trip(trip_file)
                next_trip_read = after + .5
            if trip is not None:
                lines.append(f"Fallout trip {trip[0] / 1000:.3f} km")
            if playtest.file is not None:
                lines.append("Recording playtest landmarks")
            elif playtest.error:
                lines.append("Playtest log failed - see tracker.log")
            if detail:
                lines.append(detail)
            if h > w:
                # Wrap the HUD above the picture so that the feet stay in view.
                lines = [part for line in lines for part in textwrap.wrap(line, width=35)]
            hud_height = max(180, len(lines)*26+8) if h > w else 0
            preview = cv2.copyMakeBorder(preview, controls.height+hud_height, 0, 0, 0, cv2.BORDER_CONSTANT)
            controls.draw(preview, calibrating=guide is not None, calibrated=gait is not None, armed=armed,
                          rack=bool(watch and (controller_rack or floor is not None or corner)),
                          top_bar=corner in ("bar_done","bar_unsaved","parts_done") and rack_now < watch.expires,
                          rear_post=corner in ("rear_done","rear_unsaved","parts_done") and rack_now < watch.expires)
            for i,line in enumerate(lines):
                p=(8,controls.height+22+26*i)
                cv2.putText(preview,line,p,cv2.FONT_HERSHEY_SIMPLEX,.63,(0,0,0),4)
                cv2.putText(preview,line,p,cv2.FONT_HERSHEY_SIMPLEX,.63,(255,255,255),1)
            cv2.imshow(window,preview)


if __name__ == "__main__":
    main()
