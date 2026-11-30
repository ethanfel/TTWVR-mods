"""Register a fixed webcam view of the rack floor to the headset's room."""
import argparse
from collections import deque
import json
from pathlib import Path
import secrets
import socket
import struct
import time
import tomllib

import cv2
import numpy as np

from .model import ROOT

MAP = ROOT / "rack-camera.json"
CORNERS = ("near left", "near right", "far right", "far left")
# +X to the player's right when facing the far posts; +Z towards the near posts.
FLOOR = np.float32([[-.5,.5],[.5,.5],[.5,-.5],[-.5,-.5]])
PORT = 37942
PACKET = struct.Struct("<4sIQff")
ACK = struct.Struct("<4sI")
STATUS = struct.Struct("<4sIQ")
AUTO_PACKET = struct.Struct("<4sIQffQ")


def room_socket():
    sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    sock.connect(("127.0.0.1", PORT))
    sock.setblocking(False)
    return sock


CORNER_STATES = {b"RKHW":"tracking", b"RKHP":"place", b"RKHD":"done",
                 b"RKBP":"back", b"RKFP":"front", b"RKQP":"quick",
                 b"RKBE":"back_retry", b"RKFE":"front_retry", b"RKQE":"quick_retry",
                 b"RKHE":"unsaved", b"RKTP":"top_bar", b"RKTD":"bar_done", b"RKTU":"bar_unsaved",
                 b"RKPP":"rear_post", b"RKPU":"rear_unsaved", b"RKPD":"parts_done", b"RKPO":"rear_done"}


class RackWatch:
    """A tracked game room requests alignment until its outline is anchored."""
    def __init__(self):
        self.sock = room_socket()
        self.next_probe = self.expires = 0.
        self.cookie = self.generation = None
        self.corner_state = None

    def request_corner(self, now, *, part=None):
        tag = {None: b"RKHR", "top_bar": b"RKTR", "rear_post": b"RKRR"}[part]
        if self.corner_state is not None and now < self.expires:
            try:
                self.sock.send(STATUS.pack(tag,secrets.randbits(32) or 1,self.generation))
            except (BlockingIOError, ConnectionResetError, ConnectionRefusedError):
                pass

    def close(self):
        self.sock.close()

    def poll(self, now):
        try:
            packet = self.sock.recv(64)
            if len(packet) == STATUS.size and now <= self.next_probe:
                tag, cookie, generation = STATUS.unpack(packet)
                if (tag == b"RKN2" or tag in CORNER_STATES) and cookie == self.cookie and generation:
                    self.generation = generation
                    self.corner_state = CORNER_STATES.get(tag)
                    self.expires = now + 2.
        except (BlockingIOError, ConnectionResetError, ConnectionRefusedError):
            pass
        if now >= self.next_probe:
            self.cookie = secrets.randbits(32) or 1
            self.next_probe = now + .75
            try:
                self.sock.send(ACK.pack(b"RKQ2", self.cookie))
            except (ConnectionResetError, ConnectionRefusedError):
                pass
        return self.generation if now < self.expires and self.corner_state is None else None


def patches(image, corners):
    gray = cv2.cvtColor(image, cv2.COLOR_BGR2GRAY)
    size = int(round(min(gray.shape)*.075)) | 1
    return [cv2.resize(cv2.getRectSubPix(gray, (size, size), tuple(map(float, pt))),
                       (20, 20), interpolation=cv2.INTER_AREA) for pt in corners]


def make_map(image, corners, rotation):
    h, w = image.shape[:2]
    corners = np.asarray(corners, np.float32)
    if (corners.shape != (4, 2) or not cv2.isContourConvex(corners) or
            abs(cv2.contourArea(corners)) < .025*w*h or
            np.any(corners < 0) or np.any(corners >= [w,h])):
        raise ValueError("Select the four distinct post bases in perimeter order")
    return dict(size=[w,h], rotation=rotation, corners=corners.tolist(),
                patches=[p.tolist() for p in patches(image, corners)])


class RackMap:
    def __init__(self, data):
        self.size, self.rotation = data["size"], data["rotation"]
        self.mapped_corners = np.float32(data["corners"])
        self.last_verified = -1e10
        self.corners = self.mapped_corners.copy()
        self.reference = np.asarray(data["patches"], np.uint8)
        if self.corners.shape != (4,2) or self.reference.shape != (4,20,20):
            raise ValueError("Incomplete rack map")
        self.set_corners(self.corners)

    def set_corners(self, corners):
        self.corners = np.float32(corners)
        self.to_floor = cv2.getPerspectiveTransform(self.corners, FLOOR)
        center = cv2.perspectiveTransform(np.zeros((1,1,2),np.float32),np.linalg.inv(self.to_floor))
        self.center_px = tuple(map(int,np.rint(center[0,0])))

    def matches(self, image, rotation):
        now = time.monotonic()
        if rotation != self.rotation or list(image.shape[:2][::-1]) != self.size:
            self.last_verified = -1e10
            return False
        # The Elgato's image can shift slightly while the lens/exposure settles.
        # Locate the four saved patches and register the floor to their actual pixels.
        gray = cv2.cvtColor(image, cv2.COLOR_BGR2GRAY)
        side = round(min(gray.shape)*.075) | 1
        pixels_per_cell = side/20.
        indices, found = [], []
        for i, (corner, reference) in enumerate(zip(self.mapped_corners,self.reference)):
            if np.std(reference) < 5:
                continue
            crop = cv2.getRectSubPix(gray,(2*side,2*side),tuple(map(float,corner)))
            search = cv2.resize(crop,(40,40),interpolation=cv2.INTER_AREA)
            scores = cv2.matchTemplate(search,reference,cv2.TM_CCOEFF_NORMED)
            _, score, _, (x,y) = cv2.minMaxLoc(scores)
            if score < .80 or max(abs(x-10),abs(y-10)) > 7 or np.std(search[y:y+20,x:x+20]) < 5:
                continue
            indices.append(i)
            found.append(corner + np.float32([x-10,y-10])*pixels_per_cell)
        if len(found) == 2 and now-self.last_verified <= 1.5:
            # Two visible bases can confirm a recent fit, but cannot establish one.
            if np.max(np.linalg.norm(self.corners[indices]-found,axis=1)) <= 1.4*pixels_per_cell:
                self.last_verified = now
                return True
        if len(found) < 3:
            return False
        matrix, inliers = cv2.estimateAffinePartial2D(self.mapped_corners[indices],np.float32(found),
                                                      ransacReprojThreshold=1.6*pixels_per_cell)
        if matrix is None or np.count_nonzero(inliers)<3:
            return False
        corners = cv2.transform(self.mapped_corners[:,None,:],matrix)[:,0]
        if np.max(np.linalg.norm(corners-self.mapped_corners,axis=1)) > 8*pixels_per_cell:
            return False
        self.set_corners(corners)
        self.last_verified = now
        return True

    def stance(self, points, threshold, require_forward=False):
        # Transform heel and toe individually on the floor before averaging.
        self.stance_issue = "feet"
        marks = np.asarray(points)[[3,4,9,10]]
        if not np.isfinite(marks).all() or min(marks[:,2]) < threshold:
            return None
        self.stance_issue = "inside"
        mapped = cv2.perspectiveTransform(np.float32(marks[:,None,:2]), self.to_floor)[:,0]
        if not np.isfinite(mapped).all() or np.max(np.abs(mapped)) > .53:
            return None
        # Reject a stance clearly facing the near side on both shoes.
        self.stance_issue = "facing"
        if np.all(mapped[[0,2],1]-mapped[[1,3],1] > .055):
            return None
        if require_forward:
            # Mean heel-to-toe direction accommodates a natural toes-out stance.
            dx, dz = (mapped[[0,2]] - mapped[[1,3]]).mean(0)
            if -dz < .035 or abs(dx) > .8 * -dz:
                return None
        feet = mapped.reshape(2,2,2).mean(1)
        self.stance_issue = "feet"
        if not .08 < np.linalg.norm(feet[0]-feet[1]) < .70:
            return None
        return feet


def hands_up_to_retry(points, arms, threshold):
    if points is None or len(arms) != 4:
        return None
    # Both wrists above their corresponding shoulders, using torso length for scale.
    p = np.asarray(points)
    wrists = np.asarray(arms)[[1,3]]
    shoulders, hips = p[[5,11]], p[[0,6]]
    marks = np.vstack((wrists, shoulders, hips))
    if not np.isfinite(marks).all() or min(marks[:,2]) < threshold:
        return None
    torso = hips[:,1]-shoulders[:,1]
    return bool(np.all(torso>0) and np.all(shoulders[:,1]-wrists[:,1] > .20*torso))


class RackRetry:
    def __init__(self):
        self.lowered = False
        self.since = self.last = None

    def update(self, now, raised):
        if raised is False:
            self.lowered = True
        if not self.lowered or not raised:
            self.since = self.last = None
            return False
        if self.last is None or now-self.last > .18:
            self.since = now
        self.last = now
        return now-self.since >= .65


RACK_HINTS = {
    "map": "The webcam cannot match the metal posts to the rack map.",
    "feet": "The camera needs a clear view of both shoes. Stand with your feet a little apart.",
    "inside": "Stand inside the four posts with both feet on the floor.",
    "facing": "Point both feet toward the back wall, with your back to the webcam.",
    "steady": "Plant both feet and hold still for a moment.",
    "game": "Check that Fallout is visible in the headset and look straight ahead.",
}


class Alignment:
    def __init__(self, floor, now, generation=None):
        self.floor = floor
        self.generation = generation
        self.confirmed = False
        self.ready = now+5.
        self.reason = "steady"
        self.hinted = False
        self.counts = {reason: 0 for reason in RACK_HINTS}
        self.samples = deque()
        self.sock = room_socket()
        self.nonce = secrets.randbits(32) or 1
        self.sent = self.checked = -1e10
        self.match = False

    def close(self):
        self.sock.close()

    def waiting(self, reason):
        self.reason = reason
        self.counts[reason] += 1
        return False, RACK_HINTS[reason]

    def update(self, now, captured, image, rotation, points, threshold, room_available=True):
        if now < self.ready:
            return False, f"Back to the webcam, face the far end and hold still ({self.ready-now:.0f}s)"
        try:
            if self.sock.recv(32) == ACK.pack(b"RKO1",self.nonce):
                self.confirmed = True
                return True, "Rack aligned. Check posts in passthrough before walking."
        except (BlockingIOError, ConnectionResetError, ConnectionRefusedError):
            pass
        if now >= self.ready+15.:
            return True, "Rack alignment stopped. " + RACK_HINTS[self.reason]
        if not room_available:
            self.samples.clear()
            return self.waiting("game")
        if now-self.checked >= .35:
            self.match = self.floor.matches(image, rotation)
            self.checked = now
        if not self.match:
            return self.waiting("map")
        if points is None or not 0 <= now-captured <= .18:
            return self.waiting("feet")
        feet = self.floor.stance(points, threshold, self.generation is not None)
        if feet is None:
            return self.waiting(self.floor.stance_issue)
        if self.samples and captured-self.samples[-1][0] > .18:
            self.samples.clear()
        self.samples.append((captured,feet))
        while self.samples and captured-self.samples[0][0] > 1.:
            self.samples.popleft()
        samples = np.asarray([s for _,s in self.samples])
        if len(samples)<8 or captured-self.samples[0][0] < .75 or np.max(np.ptp(samples,axis=0)) > .045:
            return self.waiting("steady")
        if now-self.sent >= .12:
            x,z = np.median(samples,axis=0).mean(0)
            stamp = time.time_ns()//1000 - int(1e6*(now-captured))
            if self.generation is None:
                packet = PACKET.pack(b"RKA1",self.nonce,stamp,x,z)
            else:
                packet = AUTO_PACKET.pack(b"RKB2",self.nonce,stamp,x,z,self.generation)
            self.sock.send(packet)
            self.sent = now
        return self.waiting("game")


def main():
    parser = argparse.ArgumentParser(description="Mark the four physical upright bases in the webcam image.")
    parser.add_argument("--rotate", type=int, choices=(0,90,180,270))
    args = parser.parse_args()
    from .camera import Camera, upright_frame
    settings = tomllib.loads((ROOT/"settings.toml").read_text())
    gait_file = ROOT/"calibration.json"
    angle = args.rotate if args.rotate is not None else (json.loads(gait_file.read_text()).get("rotation",0) if gait_file.exists() else 0)
    camera = Camera(settings["camera"])
    try:
        deadline = time.monotonic()+8
        while not camera.failure and time.monotonic()<deadline and (camera.latest is None or camera.latest[3]<20):
            time.sleep(.04)
        if camera.latest is None:
            raise SystemExit("No camera frame. Close the walking tracker before mapping.")
        image = upright_frame(camera.latest[1],angle)
    finally:
        camera.close()
    scale = min(1.,800/image.shape[0],1000/image.shape[1])
    base = cv2.resize(image,None,fx=scale,fy=scale)
    corners = []
    window = "Map rack"
    cv2.namedWindow(window)
    def click(event,x,y,*_):
        if event == cv2.EVENT_LBUTTONDOWN and y>=42 and len(corners)<4:
            corners.append((x/scale,(y-42)/scale))
    cv2.setMouseCallback(window,click)
    try:
        while True:
            canvas = cv2.copyMakeBorder(base,42,0,0,0,cv2.BORDER_CONSTANT)
            for x,y in corners:
                cv2.circle(canvas,(round(x*scale),42+round(y*scale)),5,(40,245,240),2)
            title = "Click base: "+CORNERS[len(corners)] if len(corners)<4 else "Enter saves | Backspace undoes"
            cv2.putText(canvas,title,(8,27),cv2.FONT_HERSHEY_SIMPLEX,.65,(250,250,250),1,cv2.LINE_AA)
            cv2.imshow(window,canvas)
            key = cv2.waitKey(30)&255
            if key == 27 or cv2.getWindowProperty(window,cv2.WND_PROP_VISIBLE)<1:
                break
            if key in (8,127) and corners:
                corners.pop()
            if key in (10,13) and len(corners)==4:
                data=make_map(image,corners,angle)
                temp=MAP.with_suffix(".tmp")
                temp.write_text(json.dumps(data))
                temp.replace(MAP)
                print("Saved",MAP)
                break
    finally:
        cv2.destroyAllWindows()


if __name__ == "__main__":
    main()
