"""Display the rack measurements saved by Fallout's rack layer in the tracker window."""
from configparser import ConfigParser, Error as IniError
from pathlib import Path

import cv2
import numpy as np

from .rack import FLOOR


def load_rack_setup(path):
    ini = ConfigParser(interpolation=None, strict=False, inline_comment_prefixes=(";",))
    try:
        with Path(path).open(encoding="utf-8-sig") as stream:
            ini.read_file(stream)
        cfg = ini["RackGhost"]
        if not cfg.getboolean("Enabled", False) or cfg.getfloat("Opacity", .055) <= 0:
            return None, None
        mode = cfg.getint("HandCorner", 0)
    except (OSError, IniError, ValueError, KeyError) as error:
        print(f"Rack settings unavailable: {error}", flush=True)
        return None, None
    return mode, _preview(ini, cfg, mode == 2)


def load_rack_preview(path):
    return load_rack_setup(path)[1]


def _preview(ini, cfg, measured):
    try:
        fit = ini["RackGhostFit"] if ini.has_section("RackGhostFit") else {}
        key = ()
        if measured:
            key = tuple(map(float, fit.get("InteriorV1", "").split()))
            if len(key) != 5 or not all(np.isfinite(key)):
                return None
            width, lx, lz, rx, rz = key
            if not (.45 <= width <= 3 and .45 <= rx-lx <= 3 and .4 <= min(lz,rz)
                    and max(lz,rz) <= 3 and abs(lz-rz) < .25
                    and abs(lx+width/2) < .24 and abs(rx-width/2) < .24):
                return None
        else:
            width = cfg.getfloat("PostWidthM", 1.15)
            lx, rx = -width/2, width/2
            lz = rz = cfg.getfloat("PostDepthM", 1.10)
        height = cfg.getfloat("TopFrameM", 2.04)
        if not (1 <= height <= 3 and .45 <= width <= 3 and .4 <= lz <= 3):
            return None
        # Near left, near right, far right, far left, as in the webcam map.
        corners = np.float32([[lx,0,lz], [rx,0,rz], [width/2,0,0], [-width/2,0,0]])
        segments = []
        def line(a, b, color=(144,157,152)):
            segments.append((a, b, color))
        upper = corners+[0,height,0]
        for i in range(4):
            j = (i+1)%4
            line(corners[i], upper[i])
            line(upper[i], upper[j])
            if i != 0:
                line(corners[i], corners[j])
        for i, name in ((0,"FrontBarHeightM"), (1,"SideBarHeightM"), (3,"SideBarHeightM")):
            y = cfg.getfloat(name, 0)
            if 0 < y <= height:
                line(corners[i]+[0,y,0], corners[(i+1)%4]+[0,y,0])

        def part(record):
            try:
                values = np.array([float(v) for v in fit.get(record+"V1","").split()])
            except ValueError:
                return None
            if (fit.get(record+"Retry","0") == "1" or values.size != 11
                    or not np.isfinite(values).all() or np.max(np.abs(values[5:])) > 3
                    or not np.allclose(values[:5], key, rtol=0, atol=.0001)):
                return None
            return values[5:].reshape(2,3)
        pullup = cfg.getfloat("PullupHeightM", 2.164)
        if 0 < pullup <= 3:
            if measured and cfg.getboolean("MeasureTopBar", True):
                bar = part("TopBar")
            else:
                bar = [[lx*.96,pullup,lz*.89],[rx*.96,pullup,rz*.89]]
            if bar is not None:
                line(*bar, (190,205,191))
        if cfg.getboolean("RearCenterPost", True):
            post = part("RearPost") if measured and cfg.getboolean("MeasureRearPost", False) else np.zeros((2,3))
            if post is not None:
                x, _, z = np.mean(post, axis=0)
                line([x,0,z], [x,height,z], (64,154,210))
        return RackPreview(corners, segments)
    except (OSError, IniError, ValueError, KeyError, cv2.error) as error:
        print(f"Rack preview unavailable: {error}", flush=True)
        return None


class RackPreview:
    """Draw an axonometric cage to scale and project registered shoes onto its floor."""
    def __init__(self, corners, segments):
        self.to_metres = cv2.getPerspectiveTransform(FLOOR, np.ascontiguousarray(corners[:,[0,2]]))
        self.projection = np.float32([[.866, 0, -.5], [-.171, -.940, -.296]])
        edges = np.array([[a,b] for a,b,_ in segments]) @ self.projection.T
        flat = edges.reshape(-1,2)
        self.scale = min(np.array([105,126])/np.maximum(np.ptp(flat, axis=0), .001))
        self.offset = np.float32([8,21])-flat.min(axis=0)*self.scale
        self.panel = np.full((154,124,3), (26,27,25), np.uint8)
        cv2.putText(self.panel, "Rack", (7,14), cv2.FONT_HERSHEY_SIMPLEX, .40, (200,207,202), 1, cv2.LINE_AA)
        for (a,b), (_,_,color) in zip(np.rint(edges*self.scale+self.offset).astype(int), segments):
            cv2.line(self.panel, tuple(a), tuple(b), color, 1, cv2.LINE_AA)
        cv2.drawMarker(self.panel, self.project(corners.mean(axis=0)), (150,178,163), cv2.MARKER_CROSS, 6, 1)

    def project(self, p):
        return tuple(np.rint(self.projection @ p*self.scale+self.offset).astype(int))

    def draw(self, preview, registered_floor, points, threshold):
        h,w = self.panel.shape[:2]
        if preview.shape[0] < h+8 or preview.shape[1] < w+8:
            return
        dest = preview[4:4+h, -4-w:-4]
        dest[:] = self.panel
        if registered_floor is None or points is None:
            return
        transform = self.to_metres @ registered_floor.to_floor
        for shoe in np.asarray(points)[[3,4,9,10]].reshape(2,2,3):
            if np.min(shoe[:,2]) < threshold or not np.isfinite(shoe).all():
                continue
            metres = cv2.perspectiveTransform(np.float32(shoe[:,None,:2]), transform)
            x,z = metres.mean(axis=(0,1))
            if np.isfinite([x,z]).all() and max(abs(x),abs(z)) < 4.:
                cv2.circle(dest, self.project([x,0,z]), 3, (90,220,140), -1, cv2.LINE_AA)
