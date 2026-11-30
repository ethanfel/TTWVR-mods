"""Local avatar source. Its only live input is a bounded set of bone directions."""
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
import json
import math
import os
from pathlib import Path
import subprocess
import sys
import threading
import time

from .trip import read_trip, trip_path

ROOT = Path(__file__).resolve().parents[1]
VIEW = ROOT / "avatar"
THREE = VIEW / "node_modules/three/build"
ROUTES = {
    "/": (VIEW / "index.html", "text/html; charset=utf-8"),
    "/avatar.js": (VIEW / "avatar.js", "text/javascript"),
    "/injuries.js": (VIEW / "injuries.js", "text/javascript"),
    "/three.module.min.js": (THREE / "three.module.min.js", "text/javascript"),
    "/three.core.min.js": (THREE / "three.core.min.js", "text/javascript"),
    "/wanderer.json": (ROOT / "build/avatar/wanderer.json", "application/json"),
}
IDLE = b'{"tracked":false}'
LIMBS = ((5,12,.56), (12,13,.51), (11,14,.56), (14,15,.51),
         (0,1,.86), (1,2,.83), (6,7,.86), (7,8,.83))


def limit(x, bound):
    return max(-bound, min(bound, x))


def bone_pose(points, confidence):
    # 12 gait points, 4 arm points, nose and the two eye centers (COCO order).
    if len(points) != 19:
        return None
    def good(i):
        x, y, score = points[i]
        return score >= confidence and all(map(math.isfinite, (x, y, score)))
    sides = [(hip, shoulder) for hip, shoulder in ((0,5),(6,11)) if good(hip) and good(shoulder)]
    if not sides:
        return None
    def midpoint(i, j):
        return [(points[i][k]+points[j][k])*.5 for k in (0, 1)]
    sx, sy = (sum(points[s][k] for _,s in sides)/len(sides) for k in (0,1))
    hx, hy = (sum(points[h][k] for h,_ in sides)/len(sides) for k in (0,1))
    scale = math.hypot(hx-sx, hy-sy)
    if scale < 8:
        return None
    # A side view projects forward reaches across the image. Shoulder separation
    # measures how much of that displacement can safely animate sideways motion.
    pair = good(5) and good(11)
    shoulder_dx = points[5][0]-points[11][0] if pair else 0.
    handed = 1 if shoulder_dx >= 0 else -1
    frontal = min(1., abs(shoulder_dx)/(.72*scale)) if pair else 0.
    turn = limit(handed*(points[16][0]-sx)/scale, .5) if pair and good(16) else 0.
    roll = limit(math.atan2(handed*(hx-sx), hy-sy), .18)*frontal
    head_roll = head_pitch = 0.
    if good(17) and good(18):
        _, eyes_y = midpoint(17,18)
        head_roll = limit(math.atan2(points[18][1]-points[17][1],
                                     max(.09*scale, abs(points[17][0]-points[18][0])))-roll, .30)
        if good(16):
            head_pitch = limit(((points[16][1]-eyes_y)/scale-.11)*1.8, .32)
    directions = []
    for index, (a,b,length) in enumerate(LIMBS):
        if not good(a) or not good(b):
            directions.append(None)
            continue
        dx = handed*(points[b][0]-points[a][0]) / (scale*length)
        dy = (points[a][1]-points[b][1]) / (scale*length)
        dx *= frontal
        magnitude = math.hypot(dx,dy)
        # One view measures projected limb lengths. Use a restrained depth estimate.
        depth = math.sqrt(max(0., 1-min(1.,magnitude)**2))
        dz = depth * (-.58 if index in (5,7) else .72)
        norm = math.hypot(dx,dy,dz)
        directions.append([round(c/norm,4) for c in (dx,dy,dz)] if norm>.05 else None)
    return dict(tracked=True, torso=[round(turn*.40,4),round(roll,4)],
                head=[round(turn*.55,4),round(head_pitch,4),round(head_roll,4)], limbs=directions)


def stride_state(gait, t, speed):
    """Send cadence, movement strength and recent swing timing; no camera coordinates."""
    interval = gait.previous_interval if gait.last_edge is not None and t-gait.last_edge < 1.2 else None
    if not interval and gait.feet.last_edge is not None and t-gait.feet.last_edge < 1.2:
        interval = gait.feet.interval
    interval = max(.23, min(.9, interval or gait.c.normal_interval))
    shoe = gait.shoe_steps
    age = t-shoe.last_step if shoe.last_step is not None else 2.
    side = shoe.last_side if shoe.last_side in (0,1) and 0 <= age < interval else -1
    return [round(max(0., min(1., speed / max(.01, gait.cap))), 3), round(interval, 3),
            side, round(age, 3) if side != -1 else 0.]


BODY_PARTS = ("head", "torso", "leftArm", "rightArm", "leftLeg", "rightLeg")
BODY_TIMEOUT = 6.0
# NTFS write timestamps and Python 3.11 system time can land on adjacent Windows clock ticks.
BODY_CLOCK_SLOP = .1


class BodyStatus:
    """Read the small game heartbeat independently of pose and equipment updates."""
    def __init__(self, game_config):
        self.path = None
        self.last_valid = (0., None)
        if game_config is not None:
            try:
                config = json.loads(game_config.read_text(encoding="utf-8-sig"))
                origin = Path(config["report"]) if "report" in config else Path(config["data"])
                self.path = origin.parent / "WebcamWalkBody.tsv"
            except (OSError, ValueError, KeyError, TypeError):
                pass

    def current(self):
        if self.path is None:
            return None
        now = time.time()
        try:
            with self.path.open("rb") as stream:
                stamp = os.fstat(stream.fileno()).st_mtime
                if not -BODY_CLOCK_SLOP <= now - stamp <= BODY_TIMEOUT:
                    return None
                raw = stream.read(257)
            fields = raw.strip().split(b"\t")
            if len(raw) > 256 or len(fields) != 9 or fields[0] != b"1" or fields[-1] != b"90210":
                raise ValueError("Incomplete game report")
            hp, *condition = map(float, fields[1:-1])
            if not all(map(math.isfinite, (hp, *condition))):
                raise ValueError("Invalid actor value")
            result = {name: min(100., max(0., value)) for name, value in zip(BODY_PARTS, condition)}
            result["hp"] = max(0., hp)
            self.last_valid = stamp, result
            return result
        except FileNotFoundError:
            return None
        except (OSError, ValueError):
            # JIP can briefly have the file open for rewriting.
            stamp, result = self.last_valid
            return result if -BODY_CLOCK_SLOP <= now - stamp <= BODY_TIMEOUT else None


class AvatarSource:
    def __init__(self, port=37943, game_config=None):
        self.snapshot = (0., IDLE)
        self.body = BodyStatus(game_config)
        self.trip_file = trip_path(game_config) if game_config is not None else None
        for file, _ in ROUTES.values():
            if not file.is_file():
                raise FileNotFoundError(file)
        source = self

        class Handler(BaseHTTPRequestHandler):
            def do_GET(self):
                if self.headers.get("Host") != f"127.0.0.1:{self.server.server_port}":
                    self.send_error(403)
                    return
                if self.path == "/pose":
                    stamp, payload = source.snapshot
                    if stamp is not None and time.monotonic()-stamp > .35:
                        payload = IDLE
                    mime = "application/json"
                elif self.path == "/trip":
                    trip = read_trip(source.trip_file)
                    payload = json.dumps(trip[0] if trip is not None else None, allow_nan=False).encode()
                    mime = "application/json"
                elif self.path == "/body":
                    payload = json.dumps(source.body.current(), allow_nan=False).encode()
                    mime = "application/json"
                elif self.path == "/outfit-version":
                    try:
                        stamp = (ROOT/"build/avatar/outfit.json").stat()
                        payload = f"{stamp.st_mtime_ns}-{stamp.st_size}".encode()
                    except FileNotFoundError:
                        payload = b""
                    mime = "text/plain"
                elif self.path == "/outfit.json":
                    try:
                        payload = (ROOT/"build/avatar/outfit.json").read_bytes()
                    except OSError:
                        self.send_error(404)
                        return
                    mime = "application/json"
                elif self.path in ROUTES:
                    file, mime = ROUTES[self.path]
                    try:
                        payload = file.read_bytes()
                    except OSError:
                        self.send_error(404)
                        return
                else:
                    self.send_error(404)
                    return
                self.send_response(200)
                self.send_header("Content-Type", mime)
                self.send_header("X-Content-Type-Options", "nosniff")
                self.send_header("Permissions-Policy", "camera=(), microphone=(), display-capture=()")
                self.send_header("Content-Security-Policy", "default-src 'none'; script-src 'self'; connect-src 'self'; img-src data:; style-src 'unsafe-inline'; frame-ancestors 'none'; base-uri 'none'")
                self.send_header("Cache-Control", "no-store" if self.path in ("/pose", "/body", "/trip") else "no-cache")
                self.send_header("Content-Length",str(len(payload)))
                self.end_headers()
                try:
                    self.wfile.write(payload)
                except (BrokenPipeError, ConnectionResetError):
                    pass

            def log_message(self, *args):
                pass

        self.http = ThreadingHTTPServer(("127.0.0.1",port), Handler)
        self.worker = threading.Thread(target=self.http.serve_forever, daemon=True)
        self.worker.start()
        self.wardrobe = None
        if game_config is not None and game_config.is_file():
            # PyFFI converts gear in a separate process so the camera can keep its cadence.
            try:
                with (ROOT/"build/avatar/gear.log").open("a", encoding="utf8") as log:
                    self.wardrobe = subprocess.Popen(
                        [sys.executable,"-B","-m","tools.avatar_wardrobe","--config",str(game_config),"--watch"],
                        cwd=ROOT, stdout=log, stderr=log,
                        creationflags=getattr(subprocess,"CREATE_NO_WINDOW",0) | getattr(subprocess,"BELOW_NORMAL_PRIORITY_CLASS",0))
            except OSError as exc:
                print(f"Avatar gear worker unavailable: {exc}",flush=True)

    def pause(self):
        self.snapshot = (None, b'{"tracked":false,"sleeping":true}')

    def update(self, points, confidence, stride=None):
        pose = None if points is None else bone_pose(points, confidence)
        if pose is not None and stride is not None:
            pose["stride"] = stride
        self.snapshot = (time.monotonic(), json.dumps(pose, allow_nan=False).encode() if pose else IDLE)

    def close(self):
        self.snapshot = (0.,IDLE)
        if self.wardrobe is not None and self.wardrobe.poll() is None:
            self.wardrobe.terminate()
            try: self.wardrobe.wait(3)
            except subprocess.TimeoutExpired:
                self.wardrobe.kill()
                self.wardrobe.wait()
        self.http.shutdown()
        self.http.server_close()
        self.worker.join()
