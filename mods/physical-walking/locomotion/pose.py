import math

import cv2
import numpy as np
import onnxruntime as ort
from .model import POSE_MODELS

# COCO-WholeBody indices. Per-side layout is hip, knee, ankle, big toe, heel, shoulder.
INDICES = [11, 13, 15, 17, 19, 5, 12, 14, 16, 20, 22, 6]
ARM_INDICES = [7, 9, 8, 10]  # Left elbow/wrist, then right elbow/wrist.
EDGES = [(0, 1), (1, 2), (2, 3), (2, 4), (0, 5), (0, 6), (5, 11),
         (6, 7), (7, 8), (8, 9), (8, 10), (6, 11)]


class Estimator:
    def __init__(self, settings):
        name = settings.get("model", "rtmw-m")
        if name not in POSE_MODELS:
            raise ValueError(f"Unknown pose model {name!r}. Choices: {list(POSE_MODELS)}")
        model = POSE_MODELS[name]
        if not model.is_file():
            raise FileNotFoundError(f"Install the pose model with python -m locomotion.model {name}")
        opts = ort.SessionOptions()
        opts.intra_op_num_threads = settings["threads"]
        mode = settings.get("provider", "auto")
        available = ort.get_available_providers()
        choices = {"cpu": "CPUExecutionProvider", "directml": "DmlExecutionProvider"}
        if mode == "auto":
            provider = choices["directml"] if choices["directml"] in available else choices["cpu"]
        elif mode in choices and choices[mode] in available:
            provider = choices[mode]
        else:
            raise ValueError(f"Unavailable pose provider {mode!r}. Installed providers: {available}")
        if provider == choices["directml"]:
            opts.execution_mode = ort.ExecutionMode.ORT_SEQUENTIAL
            opts.enable_mem_pattern = False
        self.session = ort.InferenceSession(str(model), sess_options=opts, providers=[provider])
        self.provider = self.session.get_providers()[0]
        if mode != "auto" and self.provider != provider:
            raise RuntimeError(f"Requested {provider}, ONNX Runtime selected {self.provider}")
        input_spec = self.session.get_inputs()[0]
        self.input = input_spec.name
        self.height, self.width = input_spec.shape[-2:]
        # Both pinned models output horizontal and vertical SimCC scores first.
        # RTMW3D also predicts depth. Gait and avatar mapping use image coordinates.
        self.xy_outputs = [out.name for out in self.session.get_outputs()[:2]]
        self.mean = np.array([123.675, 116.28, 103.53], dtype=np.float32)
        self.std = np.array([58.395, 57.12, 57.375], dtype=np.float32)

    def estimate(self, image, roi, *, include_arms=False, include_head=False):
        h, w = image.shape[:2]
        x, y, rw, rh = roi
        # Fit the chosen player box into the network input without distorting limb geometry.
        factor = min(self.width / (rw*w), self.height / (rh*h)) / 1.10
        matrix = np.float32([[factor, 0, self.width/2 - factor*w*(x+rw/2)],
                             [0, factor, self.height/2 - factor*h*(y+rh/2)]])
        crop = cv2.warpAffine(image, matrix, (self.width, self.height))
        rgb = cv2.cvtColor(crop, cv2.COLOR_BGR2RGB)
        tensor = ((rgb - self.mean) / self.std).transpose(2, 0, 1)[None]
        sim_x, sim_y = self.session.run(self.xy_outputs, {self.input: tensor})
        indices = INDICES + ARM_INDICES if include_arms else INDICES
        if include_head:
            indices = indices + [0, 1, 2]  # Nose, left eye, right eye.
        sx, sy = sim_x[0, indices], sim_y[0, indices]
        px = (sx.argmax(1) / 2 - matrix[0, 2]) / factor
        py = (sy.argmax(1) / 2 - matrix[1, 2]) / factor
        scores = np.minimum(sx.max(1), sy.max(1))
        inside = (px >= x*w) & (px < (x+rw)*w) & (py >= y*h) & (py < (y+rh)*h)
        return np.column_stack((px, py, np.where(inside, scores, 0))).tolist()


class PlayerFraming:
    """Follow the visible player and search the upright image after tracking loss."""
    def __init__(self, preferred):
        x, y, w, h = preferred
        self.aspect = w/h
        self.box = list(preferred)
        self.search_boxes = [[0., 0., 1., 1.], list(preferred)]
        for height in (.68, .45):
            width = min(1., self.aspect*height)
            columns = np.linspace(0., 1.-width, 1 + math.ceil((1.-width)/(.75*width)))
            columns = sorted(columns, key=lambda left: abs(left+width/2-(x+w/2)))
            for top in sorted((0., (1.-height)/2, 1.-height), key=lambda top: abs(top+height/2-(y+h/2))):
                for left in columns:
                    self.search_boxes.append([float(left), top, width, height])
        self.search_index = 0
        self.next_scan = None
        self.last_frame = None
        self.candidate_since = None
        self.tracking = False
        self.last_leg = None

    def follow_partial(self, dt, points, shape, min_score):
        """Keep a confirmed player's crop on a visible hip, thigh and upper body or foot."""
        if self.last_leg is None or not self.tracking or points is None:
            return False
        pose = np.asarray(points)
        hips = []
        height, width = shape[:2]
        x,y,w,h = self.box
        for side in (0,6):
            hip,knee,ankle,toe,heel,shoulder = pose[side:side+6]
            if min(hip[2],knee[2]) < min_score:
                continue
            thigh = np.linalg.norm(knee[:2]-hip[:2])
            if not .22*self.last_leg < thigh < .85*self.last_leg:
                continue
            upper = shoulder[2] >= min_score and hip[1]-shoulder[1] > .22*self.last_leg
            lower = any(pt[2] >= min_score and pt[1]-hip[1] > .45*self.last_leg for pt in (ankle,toe,heel))
            if upper or lower:
                hips.append(hip[:2])
        if not hips:
            return False
        cx,cy = np.mean(hips,axis=0) / [width,height]
        if abs(cx-x-w/2) > .65*w or abs(cy-y-h/2) > .60*h:
            return False
        alpha = 1.-math.exp(-dt/.14)
        target_x = min(max(0., cx-w/2), 1.-w)
        target_y = min(max(0., cy-h/2), 1.-h)
        self.box = [x+alpha*(target_x-x), y+alpha*(target_y-y), w, h]
        return True

    def advance(self, t, points, shape, min_score, sample):
        """Return whether this frame can drive gait. The new box is for the next frame."""
        dt = 0. if self.last_frame is None else max(0., t-self.last_frame)
        self.last_frame = t
        if self.next_scan is None:
            self.next_scan = t + .25

        single_hip = sample is not None and len(sample)>5 and not np.isfinite(sample[5])
        if sample is None or sample[2] < .35*sample[4] or (single_hip and not self.tracking):
            self.candidate_since = None
            if self.follow_partial(dt, points, shape, min_score):
                self.next_scan = t + .30
                return False
            if t >= self.next_scan:
                self.tracking = False
                self.box = self.search_boxes[self.search_index].copy()
                self.search_index = (self.search_index+1) % len(self.search_boxes)
                self.next_scan = t + .08
            return False

        if not self.tracking:
            # One plausible pose in an empty crop should not pin the search there.
            if self.candidate_since is None:
                self.candidate_since = t
            partial = not np.isfinite(sample[0]) or (len(sample) >= 8 and not np.isfinite(sample[6]))
            confirm = .14 if partial else .055
            if t-self.candidate_since < confirm:
                return False
            self.tracking = True
        self.search_index = 0
        self.next_scan = t + .30

        height, width = shape[:2]
        pose = np.asarray(points)
        visible = pose[pose[:,2] >= min_score, :2]
        low, high = visible.min(axis=0), visible.max(axis=0)
        leg = sample[4]
        self.last_leg = leg
        hips = pose[[0,6]]
        hips_y = hips[hips[:,2] >= min_score,1].mean()
        top = min(low[1]-.25*leg, hips_y-1.18*leg)
        bottom = max(high[1]+.20*leg, hips_y+1.18*leg)
        h = min(1., max(.38, (bottom-top)/height))
        w = min(1., max(self.aspect*h, (high[0]-low[0]+.65*leg)/width))
        cx, cy = (low[0]+high[0])/(2*width), (top+bottom)/(2*height)
        target = [min(max(0., cx-w/2), 1.-w), min(max(0., cy-h/2), 1.-h), w, h]
        # Smooth small landmark changes so individual steps do not jerk the crop.
        alpha = 1.-math.exp(-min(dt,.25)/.14)
        self.box = [a+(b-a)*alpha for a,b in zip(self.box, target)]
        return True


def visibility_issue(points, threshold, stale):
    if stale:
        return "delay", "Camera frame arrived too late"
    missing = []
    for base, side in ((0, "left"), (6, "right")):
        if points[base][2] < threshold:
            missing.append(f"{side} hip")
        if points[base+1][2] < threshold:
            missing.append(f"{side} knee")
        if points[base+2][2] < threshold and min(points[base+3][2], points[base+4][2]) < threshold:
            missing.append(f"{side} foot")
    detail = "Missing: " + ", ".join(missing) if missing else "Standing leg shape unclear"
    if missing and all(name.endswith(("knee", "foot")) for name in missing):
        return "feet", detail
    return "body", detail
