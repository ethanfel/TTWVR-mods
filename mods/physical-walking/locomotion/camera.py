import platform
import threading
import time

import cv2


def upright_frame(frame, rotation):
    if rotation == 0:
        return frame
    rotations = {90: cv2.ROTATE_90_CLOCKWISE, 180: cv2.ROTATE_180, 270: cv2.ROTATE_90_COUNTERCLOCKWISE}
    return cv2.rotate(frame, rotations[rotation])


def initial_player_box(config, rotation):
    x, y, w, h = config["roi"]
    if rotation in (90, 270):
        # The tracker box is defined in upright space. Preserve its physical
        # aspect ratio when the previously wide sensor becomes tall.
        width = min(1., w*(config["width"]/config["height"])**2)
        x = max(0., min(1.-width, x+w/2-width/2))
        w = width
    return [x, y, w, h]


class Camera:
    """One capture thread; discard superseded frames instead of increasing latency."""
    def __init__(self, config):
        backend = cv2.CAP_DSHOW if platform.system() == "Windows" else cv2.CAP_V4L2
        self.device = cv2.VideoCapture(config["device"], backend)
        if not self.device.isOpened():
            raise OSError(f'Cannot open camera {config["device"]} (check camera index and access)')
        for prop, value in ((cv2.CAP_PROP_FOURCC, cv2.VideoWriter_fourcc(*"MJPG")),
                            (cv2.CAP_PROP_FRAME_WIDTH, config["width"]),
                            (cv2.CAP_PROP_FRAME_HEIGHT, config["height"]),
                            (cv2.CAP_PROP_FPS, config["fps"]),
                            (cv2.CAP_PROP_BUFFERSIZE, 1)):
            self.device.set(prop, value)
        self.latest = None
        self.failure = None
        self.done = threading.Event()
        self.thread = threading.Thread(target=self._read, daemon=True)
        self.thread.start()

    def _read(self):
        try:
            count = 0
            # The capture, pose and output paths share this high-resolution clock.
            start = time.perf_counter()
            while not self.done.is_set():
                ok, frame = self.device.read()
                now = time.perf_counter()
                if not ok:
                    raise OSError("Camera disconnected or failed to deliver a frame")
                count += 1
                self.latest = (now, frame, count / max(now-start, 0.001), count)
        except Exception as exc:
            self.failure = str(exc)
        finally:
            self.device.release()

    def close(self):
        self.done.set()
        self.thread.join(0.5)
