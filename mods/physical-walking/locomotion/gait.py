"""Forward-only gait from a fixed camera. Units are fractions of standing leg length."""
from collections import deque
from dataclasses import dataclass
import math
import numpy as np


def observation(points, min_score, *, allow_partial=False):
    """Measure bilateral stride from visible feet or knees, with at least one complete leg."""
    p = np.asarray(points, dtype=float)
    if p.shape != (12, 3) or not np.isfinite(p).all():
        return None
    by_side = p.reshape(2, 6, 3)
    knees_visible = by_side[:, 1, 2] >= min_score
    both_knees = knees_visible.all()
    hips_visible = by_side[:, 0, 2] >= min_score
    both_hips = hips_visible.all()
    if not both_hips and not (allow_partial and
                              np.any(hips_visible & (by_side[:, 5, 2] >= min_score))):
        return None
    if not both_knees and not allow_partial:
        return None
    hip, knee = by_side[:, 0, :2], by_side[:, 1, :2]
    feet = []
    lengths, heights, torso = [], [], []
    for side, joints in enumerate(by_side):
        foot_points = joints[2:5]
        valid = foot_points[:, 2] >= min_score
        if valid[0] or (valid[1] and valid[2]):
            foot = foot_points[valid, :2].mean(axis=0)
            if hips_visible[side] and knees_visible[side]:
                lengths.append(np.linalg.norm(hip[side]-knee[side]) + np.linalg.norm(knee[side]-foot))
                heights.append(foot[1]-hip[side, 1])
            feet.append(foot)
        if hips_visible[side] and joints[5, 2] >= min_score:
            torso.append(hip[side, 1]-joints[5, 1])
    if not lengths or (len(feet) < 2 and (not both_knees or not allow_partial)):
        return None
    length = np.mean(lengths)
    if length < 12:
        return None
    # When only one hip is measured, use the relative positions of the two legs.
    # A missing span identifies this coordinate basis to the temporal detector.
    hip_delta = hip[0]-hip[1] if both_hips else np.zeros(2)
    thighs = knee[0]-knee[1]-hip_delta if both_knees else np.full(2, np.nan)
    signal = np.full(2, np.nan)
    if len(feet) == 2:
        signal = .75*(feet[0]-feet[1]-hip_delta)
        if both_knees:
            signal += .25*thighs
    shoulder_span = p[5,0]-p[11,0] if min(p[5,2], p[11,2]) >= min_score else np.nan
    return np.r_[signal, np.mean(heights), shoulder_span, length, hip_delta[0] if both_hips else np.nan, thighs,
                 np.mean(torso) if torso else np.nan, hip_delta[1] if both_hips else np.nan]


def cadence(times, levels, center, threshold):
    """Measure intervals between alternating excursions, never across a tracking gap."""
    previous = edge = None
    side = 0
    intervals = []
    for t, level in zip(times, levels-center):
        if t == previous:
            continue
        if previous is not None and not 0 < t-previous <= .20:
            edge, side = None, 0
        previous = t
        sign = 1 if level > threshold else -1 if level < -threshold else 0
        if sign and sign != side and (edge is None or t-edge >= .16):
            if edge is not None and t-edge <= 1.6:
                intervals.append(t-edge)
            edge, side = t, sign
    if len(intervals) < 3:
        return None
    interval = float(np.median(intervals))
    consistent = sum(.60*interval <= gap <= 1.65*interval for gap in intervals)
    if consistent < max(3, .6*len(intervals)):
        return None
    return interval, consistent


class StrideMotion:
    """Speed of opposing legs over a short baseline, in leg lengths per second."""
    def __init__(self, length, quiet_rate=None):
        self.length = length
        self.quiet_rate = quiet_rate
        self.activity = None
        self.history = deque()
        self.rate = 0.

    def update(self, t, sample):
        if self.history and t == self.history[-1][0]:
            return self.rate
        if self.history and not 0 < t-self.history[-1][0] <= .20:
            self.history.clear()
            self.rate = 0.
            self.activity = None
        dt = t-self.history[-1][0] if self.history else 0.
        # The foot and thigh differences are invariant to whole-body translation.
        coords = np.concatenate((sample[:2], sample[6:8]))
        self.history.append((t, coords))
        while len(self.history) > 1 and self.history[1][0] <= t-.12:
            self.history.popleft()
        earlier, start = self.history[0]
        if t-earlier >= .09:
            speed = np.linalg.norm(coords-start)/(self.length*(t-earlier)*math.sqrt(len(coords)/2))
            self.rate += (speed-self.rate)*(1-math.exp(-dt/.14))
            if self.quiet_rate is not None:
                # A single big pose displacement must not delay detection of planted feet.
                bounded = min(speed, 3*self.quiet_rate)
                self.activity = bounded if self.activity is None else (
                    self.activity + (bounded-self.activity)*(1-math.exp(-dt/.055)))
        return self.rate


def cycle_quality(times, levels, interval):
    """Correlation one same-foot cycle apart helps distinguish steps from jitter."""
    lagged = times-2*interval
    indices = np.searchsorted(times, lagged)
    inside = (indices > 0) & (indices < len(times))
    indices = np.clip(indices, 1, len(times)-1)
    keep = inside & (times[indices]-times[indices-1] <= .20)
    if np.count_nonzero(keep) < 10:
        return 0.
    a = levels[keep]
    b = np.interp(lagged[keep], times, levels)
    a, b = a-np.mean(a), b-np.mean(b)
    return float(a@b / max(1e-9, np.linalg.norm(a)*np.linalg.norm(b)))


def fit_stride(phases, still, length, offset, dead_zone):
    origin = np.median(still[:,offset:offset+2], axis=0)
    resting = (still[:,offset:offset+2]-origin)/length
    walks = []
    for phase in phases[1:]:
        if len(phase) >= 15:
            data = (np.array([v[offset:offset+2] for _,v in phase])-origin)/length
            walks.append((data, np.array([t for t,_ in phase])))
        else:
            walks.append((np.empty((0,2)), np.empty(0)))

    axes = [np.array([0.,1.]), np.array([1.,0.])]
    for data, _ in walks:
        if len(data):
            low, high = np.quantile(data, [.05,.95], axis=0)
            centered = np.clip(data, low, high) - np.median(data, axis=0)
            axes.append(np.linalg.svd(centered, full_matrices=False)[2][0])

    best = None
    for axis in axes:
        levels = [data @ axis for data,_ in walks]
        bounds = [np.quantile(v, [.10,.90]) if len(v) else None for v in levels]
        centers = [float(np.mean(b)) for b in bounds if b is not None]
        if not centers:
            continue
        floor = max(.008, 1.6*float(np.quantile(abs(resting @ axis), .95)))
        for midpoint in [float(np.mean(centers)), *centers]:
            spans = [min(midpoint-b[0], b[1]-midpoint) if b is not None else 0. for b in bounds]
            useful = [span for span in spans if span >= 1.15*floor]
            if not useful:
                continue
            threshold = max(floor, min(dead_zone, .4*min(useful)))
            rates = [cadence(times, v, midpoint, threshold) if span >= 1.15*threshold else None
                     for (_,times), v, span in zip(walks, levels, spans)]
            supported = [rate for rate in rates if rate is not None]
            if not supported:
                continue
            regularity = min(cycle_quality(times, v, rate[0])
                             for (_,times), v, rate in zip(walks, levels, rates) if rate)
            score = (len(supported), min(6, min(n for _,n in supported)), regularity, min(useful)/floor)
            if best is None or score > best[0]:
                best = score, offset, origin + axis*midpoint*length, axis, threshold, rates
    return best


@dataclass
class Calibration:
    center: list
    axis: list
    length: float
    height: float
    shoulder: float | None
    threshold: float
    slow_interval: float
    normal_interval: float
    hip_span: float | None = None
    channel: int = 0
    quiet_rate: float | None = None
    slow_motion: float | None = None
    normal_motion: float | None = None
    motion_weight: float = 0.
    torso_height: float | None = None

    @classmethod
    def fit(cls, phases, dead_zone=.03):
        if len(phases[0]) < 15 or phases[0][-1][0]-phases[0][0][0] < 1.:
            raise ValueError("Need a moment of visible legs while standing still.")
        still = np.array([v for _, v in phases[0]])
        length = float(np.median(still[:,4]))
        offsets = (0, 6) if still.shape[1] >= 8 else (0,)
        fits = [fit_stride(phases, still, length, offset, dead_zone) for offset in offsets]
        best = max((fit for fit in fits if fit), key=lambda fit: fit[0], default=None)
        if best is None:
            raise ValueError("Could not distinguish alternating steps from standing motion.")
        _, channel, center, axis, threshold, rates = best
        slow, normal = [rate[0] if rate else None for rate in rates]
        distinct_paces = slow is not None and normal is not None and slow >= normal*1.15
        if normal is None:
            normal = slow / 1.4
        if slow is None or slow < normal * 1.15:
            slow = normal * 1.4
        shoulders = still[np.isfinite(still[:,3]), 3]
        result = cls(center.tolist(), axis.tolist(), length, float(np.median(still[:,2])),
                     float(np.median(shoulders)) if len(shoulders) else None, float(threshold), slow, normal,
                     float(np.median(still[:,5])) if still.shape[1] > 5 else None, channel)
        if still.shape[1] > 8:
            torso = still[np.isfinite(still[:,8]) & (still[:,8] > .25*length), 8]
            if len(torso):
                result.torso_height = float(np.median(torso))
        # People often mark a faster walking pace with a larger lift at the same cadence.
        motion = []
        for phase in phases:
            tracker = StrideMotion(length)
            rates = [tracker.update(t, sample) for t,sample in phase]
            motion.append(rates[6:])
        if all(len(v) >= 10 for v in motion):
            resting = float(np.quantile(motion[0], .90))
            low, high = (float(np.median(v)) for v in motion[1:])
            if min(low,high) > 1.3*resting:
                result.quiet_rate = resting + .20*(min(low,high)-resting)
                if high > low*1.22 and high-low > .03:
                    result.slow_motion, result.normal_motion = low, high
                    result.motion_weight = .25 if distinct_paces else .90
        return result


class StrideReversals:
    """Find half-steps from reversals of hip-relative motion in the image plane."""
    # A slow foot can pause briefly at the top. Stop output immediately on stillness,
    # but keep the measured excursion until a sustained rest.
    rest_reset_seconds = .45

    def __init__(self):
        self.previous = None
        self.previous_hips = None
        self.had_hips = None
        self.position = np.zeros(4)
        self.filtered = self.position.copy()
        self.origin = self.position.copy()
        self.extreme = self.position.copy()
        self.rest_anchor = self.position.copy()
        self.last_motion = None
        self.side = -1

    def update(self, t, dt, sample, length, threshold, pivoting):
        # Keep feet and knees in a common image basis across visibility changes.
        # Only subtract hip motion if both ends of the displacement measured it.
        thighs = sample[6:8]
        feet = sample[:2] - .25*thighs if np.isfinite(thighs[0]) else sample[:2]
        coords = np.r_[feet, thighs] / length
        hips = None
        if len(sample) >= 10 and np.isfinite(sample[5]):
            hips = sample[[5,9]] / length
            coords[:2] += .75*hips
            coords[2:] += hips
        both_hips = np.isfinite(sample[5])
        if self.previous is None:
            self.previous = coords
            self.last_motion = t
        elif len(sample) < 10 and both_hips != self.had_hips:
            # Older replay observations lack vertical hip separation.
            self.previous = coords
        self.had_hips = both_hips
        change = coords-self.previous
        if hips is not None and self.previous_hips is not None:
            hip_change = hips-self.previous_hips
            change[:2] -= .75*hip_change
            change[2:] -= hip_change
        # Preserve the original blended stride when both knees were measured.
        if np.isfinite(change[2]):
            change[:2] += .25*change[2:]
        self.previous = coords
        self.previous_hips = hips
        # A foot reappearing has no measured displacement across its occlusion.
        change[~np.isfinite(change)] = 0.
        if pivoting:
            # Yaw itself sweeps feet sideways in the image. Knee/foot lift still counts.
            change[::2] = 0.
        self.position += change
        self.filtered += (self.position-self.filtered)*(1.-math.exp(-dt/.055))
        if np.linalg.norm(self.filtered-self.rest_anchor) >= .35*threshold:
            self.rest_anchor = self.filtered.copy()
            self.last_motion = t
        still = t-self.last_motion > .24
        if still:
            if t-self.last_motion > self.rest_reset_seconds:
                self.origin = self.filtered.copy()
                self.extreme = self.origin.copy()
            return 0, True
        swing = self.extreme-self.origin
        distance = np.linalg.norm(swing)
        excursion = self.filtered-self.origin
        if distance >= threshold and (self.extreme-self.filtered) @ swing >= threshold*distance:
            self.origin = self.extreme
            self.extreme = self.filtered.copy()
            self.side = -self.side
            return self.side, False
        if np.linalg.norm(excursion) > distance:
            self.extreme = self.filtered.copy()
        return 0, False


class LiftRhythm:
    """Confirm repeated excursions of a vertical leg measurement at a plausible cadence."""
    def __init__(self):
        self.reset()

    def reset(self):
        self.filtered = self.extreme = None
        self.rising = True
        self.last = self.interval = None
        self.streak = 0
        self.last_sample = None

    def update(self, t, height, excursion, max_interval, min_reversals=3):
        if not math.isfinite(height):
            return 0, False
        dt = 0. if self.last_sample is None else t-self.last_sample
        if dt > .15 or dt < 0.:
            self.reset()
            dt = 0.
        self.last_sample = t
        if self.filtered is None:
            self.filtered = self.extreme = height
        self.filtered += (height-self.filtered)*(1.-math.exp(-dt/.055))
        sign = 0
        if self.rising:
            self.extreme = max(self.extreme, self.filtered)
            if self.extreme-self.filtered >= excursion:
                sign = -1
        else:
            self.extreme = min(self.extreme, self.filtered)
            if self.filtered-self.extreme >= excursion:
                sign = 1
        if sign:
            self.rising = not self.rising
            self.extreme = self.filtered
            gap = t-self.last if self.last is not None else 0.
            plausible = .20 <= gap <= max_interval
            consistent = self.interval is None or .5*self.interval <= gap <= 1.9*self.interval
            self.streak = self.streak+1 if plausible and consistent else 1
            self.interval = gap if plausible else None
            self.last = t
        confirmed = self.streak >= min_reversals and t-self.last <= min(max_interval, 1.6*self.interval)
        return sign, confirmed


class VisibleLegStride:
    """Measure successive lifts of one foot while the far leg is occluded."""
    def __init__(self):
        self.reset()

    def reset(self):
        self.last_seen = self.last_lift = self.interval = None
        self.reach = self.ankle = None
        self.peak = None
        self.bent = False
        self.motion_anchor = None
        self.last_motion = None
        self.extended = deque()

    def update(self, t, joints, min_score, length):
        hip, knee, ankle = joints[:3]
        if not all(joint[2] >= min_score for joint in (hip, knee, ankle)):
            return None
        thigh = math.hypot(hip[0]-knee[0], hip[1]-knee[1])
        shin = math.hypot(ankle[0]-knee[0], ankle[1]-knee[1])
        total = thigh+shin
        if not (.65*length < total < 1.55*length and .27*total < shin < .73*total
                and ankle[1]-hip[1] > .58*total):
            return None
        reach = math.hypot(ankle[0]-hip[0], ankle[1]-hip[1])/total
        foot = ankle[1]/length
        dt = 0. if self.last_seen is None else t-self.last_seen
        if self.last_seen is None or not 0. <= dt <= .15:
            self.reset()
            dt = 0.
            self.reach = self.peak = reach
            self.ankle = foot
            self.motion_anchor = (reach, foot)
            self.last_motion = t
        self.last_seen = t
        alpha = 1.-math.exp(-dt/.050) if dt > 0. else 0.
        self.reach += alpha*(reach-self.reach)
        self.ankle += alpha*(foot-self.ankle)
        if (abs(self.reach-self.motion_anchor[0]) >= .014 and
                abs(self.ankle-self.motion_anchor[1]) >= .012):
            self.last_motion = t
            self.motion_anchor = (self.reach, self.ankle)

        # Measure ground and extension together so knee motion over a planted foot
        # cannot generate a lift. Re-extension rearms the next cycle.
        if self.bent:
            self.peak = min(self.peak, self.reach)
            if self.reach-self.peak >= .028:
                self.bent = False
                self.peak = self.reach
        else:
            if ankle[1]-hip[1] >= .78*total and ankle[1]-hip[1] >= .65*length:
                self.extended.append((t, self.reach, self.ankle))
            while self.extended and t-self.extended[0][0] > .60:
                self.extended.popleft()
            if any(reach-self.reach >= .032 and foot-self.ankle >= .017
                   for _, reach, foot in self.extended):
                self.extended.clear()
                self.bent = True
                self.peak = self.reach
                gap = None if self.last_lift is None else t-self.last_lift
                if gap is None or gap >= .39:
                    self.interval = gap if gap is not None and gap <= 2.0 else None
                    self.last_lift = self.last_motion = t
                    self.motion_anchor = (self.reach, self.ankle)
        if (self.interval is not None and t-self.last_lift <= min(1.8,1.35*self.interval)
                and t-self.last_motion <= .38):
            return self.interval/2.
        return None


class AlternatingFeet:
    """Time alternating foot movements in the image plane, including side steps."""
    def __init__(self):
        self.history = deque()
        self.filtered = None
        self.last_edge = self.side = self.interval = self.last_motion = None
        self.streak = 0

    def update(self, t, points, min_score, length, slow_interval, continuing):
        left, right = points[2], points[8]
        if not (left[2] >= min_score and right[2] >= min_score):
            return None
        ankles = (left[0]/length, left[1]/length, right[0]/length, right[1]/length)
        if not all(map(math.isfinite, ankles)):
            return None
        dt = t-self.history[-1][0] if self.history else 0.
        if self.filtered is None or not 0. <= dt <= .14:
            self.history.clear()
            self.last_edge = self.side = self.interval = self.last_motion = None
            self.streak = 0
            self.filtered = ankles
            dt = 0.
        alpha = 1.-math.exp(-dt/.04)
        self.filtered = tuple(a+(b-a)*alpha for a, b in zip(self.filtered, ankles))
        self.history.append((t, self.filtered))
        while len(self.history) > 1 and self.history[1][0] <= t-.16:
            self.history.popleft()
        start, previous = self.history[0]
        if t-start < .085:
            return None

        lx, ly, rx, ry = (v-p for v, p in zip(self.filtered, previous))
        left_travel, right_travel = math.hypot(lx, ly), math.hypot(rx, ry)
        if max(left_travel, right_travel) >= .030 and abs(left_travel-right_travel) >= .016:
            self.last_motion = t
            side = 0 if left_travel > right_travel else 1
            gap = None if self.last_edge is None else t-self.last_edge
            if side != self.side and (gap is None or gap >= .20):
                if gap is not None and gap <= min(1.45, 1.8*slow_interval):
                    self.streak += 1
                    self.interval = gap if self.interval is None else .5*(self.interval+gap)
                else:
                    self.streak = 1
                    self.interval = None
                self.last_edge, self.side = t, side
        needed = 2 if continuing else 3
        if (self.streak >= needed and t-self.last_motion <= .26 and
                t-self.last_edge <= min(1.25, 1.7*slow_interval)):
            return self.interval
        return None


class ShoeMotion:
    """Measure travel shared by two landmarks on the same shoe in the fixed camera image."""
    def __init__(self):
        self.history = deque()
        self.points = [None]*5
        self.since = [None]*5
        self.recent_travel = None
        self.lifting = False
        self.knee_motion = 0.

    def update(self, t, dt, joints, min_score, length):
        hip, knee, ankle, toe, heel = joints[:5]
        markers = (ankle, toe, heel, knee, hip)
        self.lifting = False
        alpha = 1.-math.exp(-dt/.055)
        for i, (x, y, score) in enumerate(markers):
            previous = self.points[i]
            if not (score >= min_score and math.isfinite(x) and math.isfinite(y)):
                self.points[i] = self.since[i] = None
            elif previous is None:
                self.points[i], self.since[i] = (x, y), t
            else:
                self.points[i] = (previous[0]+alpha*(x-previous[0]), previous[1]+alpha*(y-previous[1]))

        while self.history and t-self.history[0][0] > .38:
            self.history.popleft()
        self.knee_motion = 0.
        travel = self.recent_travel = None
        for stamp, before in self.history:
            if t-stamp < .09:
                break
            shifts = []
            for i, start in enumerate(before[:3]):
                if start is not None and self.since[i] is not None and self.since[i] <= stamp:
                    x, y = self.points[i]
                    shifts.append((x-start[0], y-start[1]))
            if t-stamp <= .17 and self.since[3] is not None and self.since[3] <= stamp:
                self.knee_motion = max(self.knee_motion, math.dist(self.points[3], before[3]))
            # A shoe and knee rising together, relative to the hip, is useful
            # on the very first step. Test them against the same observed pose.
            if (t-stamp <= .30 and len(shifts) == 3 and
                    all(self.since[j] is not None and self.since[j] <= stamp for j in (3, 4))):
                knee_rise = before[3][1]-self.points[3][1]
                hip_rise = before[4][1]-self.points[4][1]
                if (knee_rise >= .013*length and knee_rise-hip_rise >= .030*length and
                        abs(shifts[1][0]-shifts[2][0]) < .035*length and
                        abs(shifts[1][1]-shifts[2][1]) < .045*length):
                    rising = sum(-dy >= max(.040*length, hip_rise+.030*length)
                                 and abs(dx) <= -dy+.015*length for dx, dy in shifts)
                    if rising >= 2 and all(-dy >= .018*length for _, dy in shifts):
                        self.lifting = True
            for i, (dx, dy) in enumerate(shifts):
                for ex, ey in shifts[:i]:
                    # Projection onto the longer displacement rejects a jumping
                    # ankle estimate if the toe and heel stay in place.
                    shared = (dx*ex+dy*ey)/max(.001, math.hypot(dx, dy), math.hypot(ex, ey))
                    travel = max(0. if travel is None else travel, shared)
                    if t-stamp <= .17:
                        self.recent_travel = max(self.recent_travel or 0., shared)
        if not self.history or t-self.history[-1][0] >= .065:
            self.history.append((t, tuple(self.points)))
        return travel


class ShoeStepPair:
    """Confirm a walking restart from sustained movement of one shoe, then the other."""
    def __init__(self):
        self.reset()

    def reset(self):
        self.candidate = self.last_side = None
        self.candidate_since = self.last_step = self.last_motion = None
        self.paired = False

    def update(self, t, travel, length, slow_interval):
        left, right = travel
        if left is None or right is None:
            self.reset()
            return False
        max_gap = min(1.65, 2.3*slow_interval)
        if self.last_step is not None and t-self.last_step > max_gap:
            self.reset()

        larger, smaller = max(left, right), min(left, right)
        side = None
        if larger >= .048*length and larger-smaller >= .026*length and smaller <= .65*larger:
            side = 0 if left > right else 1
        if side != self.candidate:
            self.candidate = side
            self.candidate_since = t
        if side is not None and t-self.candidate_since >= .045:
            if side != self.last_side and (self.last_step is None or t-self.last_step >= .22):
                self.paired = self.last_step is not None
                self.last_side, self.last_step = side, t
        if larger >= .025*length:
            self.last_motion = t
        return self.paired and t-self.last_motion <= .28


class FootContact:
    def __init__(self):
        self.shoes = (ShoeMotion(), ShoeMotion())
        self.last_t = self.last_motion = self.moving_since = self.last_coverage = None
        self.planted_since = None
        self.travel = (None, None)
        self.quiet_since = None
        self.quiet_time = 0.
        self.braking = 1.
        self.planted = False

    def _knees_alternate(self, t, length):
        left, right = self.shoes
        for (stamp, before_l), (other_stamp, before_r) in zip(reversed(left.history), reversed(right.history)):
            if t-stamp > .17:
                break
            if (t-stamp < .09 or stamp != other_stamp or
                    any(shoe.since[3] is None or shoe.since[3] > stamp for shoe in self.shoes)):
                continue
            lx, ly = left.points[3][0]-before_l[3][0], left.points[3][1]-before_l[3][1]
            rx, ry = right.points[3][0]-before_r[3][0], right.points[3][1]-before_r[3][1]
            # Project the shorter displacement against the longer one. Both
            # knees must contribute, even when the player is side-on.
            longest = max(math.hypot(lx, ly), math.hypot(rx, ry))
            if (math.hypot(lx-rx, ly-ry) >= .040*length and
                    -(lx*rx+ly*ry) >= .010*length*longest):
                return True
        return False

    def _update_braking(self, dt, length, walking):
        # Slow the axis on fresh evidence of a stop. Keep the cadence clock
        # running so a short double-support phase doesn't require a new start.
        recent = [shoe.recent_travel for shoe in self.shoes]
        if all(motion is not None for motion in recent):
            peak = max(recent)/length
            quiet_knees = all(shoe.recent_travel < .007*length or shoe.knee_motion < .042*length
                              for shoe in self.shoes)
            quiet = peak < .015 and (quiet_knees or peak < .006)
            # Between short steps the shoes can travel just a few pixels while
            # the knees exchange position. Require a recent stride and some
            # coherent shoe travel before letting that motion ease the brake.
            if (quiet and walking and peak >= .005 and self.last_motion is not None and
                    self.last_t-self.last_motion <= .35 and self._knees_alternate(self.last_t, length)):
                quiet = False
            if quiet:
                self.quiet_time = min(.25, self.quiet_time+dt)
            else:
                self.quiet_time = max(0., self.quiet_time-3.*dt)
        elif any(motion is not None and motion >= .015*length for motion in recent):
            # An occlusion alone is neither a stop nor a reason to accelerate.
            self.quiet_time = max(0., self.quiet_time-3.*dt)
        self.braking = min(1., max(0., (.24-self.quiet_time)/.13))

    def update(self, t, points, min_score, length, swapped, walking=False):
        if swapped:
            self.shoes = self.shoes[::-1]
        dt = 0. if self.last_t is None else max(0., t-self.last_t)
        self.last_t = t
        travel = [shoe.update(t, dt, points[start:start+6], min_score, length)
                  for shoe, start in zip(self.shoes, (0, 6))]
        self.travel = travel
        self._update_braking(dt, length, walking)
        known = [d for d in travel if d is not None]
        # Require a pair of observed shoes to declare a stop. A newly hidden shoe
        # cannot restart motion if the remaining shoe is still visibly planted.
        if len(known) < 2:
            self.quiet_since = None
        if not known:
            self.moving_since = None
            if self.planted and self.last_coverage is not None and t-self.last_coverage <= .18:
                return True
            self.planted = False
            self.planted_since = self.last_motion = None
            return False
        self.last_coverage = t
        threshold = (.035 if self.planted else .019)*length
        if max(known) >= threshold:
            if self.moving_since is None:
                self.moving_since = t
            if t-self.moving_since >= .035:
                self.last_motion = t
        else:
            self.moving_since = None
        if len(known) < 2 and not self.planted:
            return False
        # A quiet pair of fully visible shoes gives a firmer stop than one foot
        # hidden at the top of its stride. Preserve the slow threshold otherwise.
        if len(known) == 2 and max(known) < .009*length:
            if self.quiet_since is None:
                self.quiet_since = t
        else:
            self.quiet_since = None
        settled = self.quiet_since is not None and t-self.quiet_since >= .14
        timeout = .28 if settled else .54
        self.planted = self.last_motion is None or t-self.last_motion > timeout
        if self.planted:
            self.last_motion = None
        if not self.planted:
            self.planted_since = None
        elif self.planted_since is None:
            self.planted_since = t
        return self.planted


class PivotStart:
    """Distinguish reorienting the feet from starting a walk after standing."""
    def __init__(self):
        self.history = deque()
        self.lifts = LiftRhythm()
        self.turn_since = self.started = None
        self.last_turn = self.last_walk = self.last_settled = -math.inf

    @staticmethod
    def _heading(points, score, length):
        def span(i, j):
            if min(points[i][2], points[j][2]) >= score:
                return (points[i][0]-points[j][0])/length
            return None

        shoes = (span(3, 4), span(9, 10))
        # Sorting the horizontal heel-to-toe vectors keeps the measurement
        # stable when the camera exchanges the left and right labels in profile.
        shoes = sorted(shoes) if None not in shoes else None
        return shoes, span(5, 11), span(0, 6)

    @staticmethod
    def _reoriented(old, new, starting):
        shoes, shoulder, hip = new
        def width_change(a, b):
            return 0. if a is None or b is None else abs(a)-abs(b)
        chest = width_change(shoulder, old[1])
        pelvis = width_change(hip, old[2])
        # Both widths shrink or grow together during yaw. Require a clearer
        # change to enter a pivot than to follow one already in progress.
        chest_limit, hip_limit = (.21, .08) if starting else (.14, .065)
        if chest*pelvis > 0. and abs(chest) > chest_limit and abs(pelvis) > hip_limit:
            return True
        if shoes is None or old[0] is None:
            return False
        a, b = shoes[0]-old[0][0], shoes[1]-old[0][1]
        shoe_turn = abs(.5*(a+b))
        both_turn = min(a, b) > .025 or max(a, b) < -.025
        torso_moved = abs(chest) > .04 or abs(pelvis) > .03
        return (shoe_turn > .12 and both_turn) or (torso_moved and shoe_turn > (.11 if starting else .08))

    def _shoulders_still_turning(self, t, shoulder):
        """Follow a measured shoulder sweep through a side-on hip occlusion."""
        if shoulder is None:
            return False
        recent = older = None
        for stamp, heading in reversed(self.history):
            width = heading[1]
            age = t-stamp
            if width is None:
                continue
            if recent is None and .15 <= age <= .30:
                recent = abs(width)
            elif .34 <= age <= .55:
                older = abs(width)
                break
        if recent is None or older is None:
            return False
        first, second = recent-older, abs(shoulder)-recent
        return first*second > 0. and min(abs(first), abs(second)) > .020 and abs(first+second) > .095

    def _stepping(self, t, legs, ankles_visible):
        # Each detector measures knee flexion together with a rising ankle.
        # Two lifts on one leg establish its cadence. The opposite leg should
        # lift about halfway between beats once the body turn is settling.
        for side, leg in enumerate(legs):
            if leg.interval is None or leg.last_lift-leg.interval < self.started:
                continue
            if not ankles_visible and leg.last_seen == t and t-leg.last_lift <= .20:
                return True
            partner = legs[1-side].last_lift
            if t-self.last_turn <= .10 or partner is None or partner < self.started:
                continue
            gap = abs(partner-leg.last_lift)
            if t-max(partner, leg.last_lift) <= .25 and .25*leg.interval <= gap <= .80*leg.interval:
                return True
        return False

    def update(self, t, points, score, length, swapped, leg_strides, shoe_travel):
        """Return true once when a pivot settles without confirmed marching."""
        heading = self._heading(points, score, length)
        while self.history and t-self.history[0][0] > .55:
            self.history.popleft()
        shoe_moved = any(d is not None and d >= .018*length for d in shoe_travel)
        starting = self.started is None
        turning = shoe_moved and any(t-stamp >= .10 and self._reoriented(old, heading, starting)
                                     for stamp, old in self.history)
        if not starting and self._shoulders_still_turning(t, heading[1]):
            turning = True
        if turning:
            if self.turn_since is None:
                self.turn_since = t
            if t-self.turn_since >= .045:
                self.last_turn = t
        else:
            self.turn_since = None
        if not self.history or t-self.history[-1][0] >= .065:
            self.history.append((t, heading))

        # A brief pause between shoe adjustments may split a single turn.
        # Keep measuring vertical rhythm across it so the first real step counts.
        recent_pivot = t-self.last_settled <= .55
        if self.started is None:
            if t-self.last_walk > .50 and self.last_turn == t:
                self.started = t
                if not recent_pivot:
                    self.lifts.reset()
            elif not recent_pivot:
                return False
        if swapped:
            self.lifts.reset()
        ankles_visible = min(points[2][2], points[8][2]) >= score
        marching = False
        if ankles_visible:
            height = (points[2][1]-points[8][1])/length
            needed = 3 if t-self.last_turn > .12 else 4
            _, marching = self.lifts.update(t, height, .045, 1.25, min_reversals=needed)
        if self.started is None:
            return False
        if not marching:
            marching = self._stepping(t, leg_strides, ankles_visible)
        if marching:
            self.started = None
            self.last_walk = t
        elif t-self.last_turn > .30:
            self.last_settled = t
            self.started = None
            return True
        return False


class Gait:
    def __init__(self, calibration, cap=.85, stop=.7):
        self.c, self.cap, self.stop = calibration, cap, stop
        self.steps = 0
        self.reset()

    def reset(self):
        self.pivot = PivotStart()
        self.contact = FootContact()
        self.shoe_steps = ShoeStepPair()
        self._reset_walking()

    def _reset_walking(self):
        self.feet = AlternatingFeet()
        self.first_step_side = None
        self.first_step_until = -math.inf
        self.last_primary_walk = self.handover_until = -math.inf
        self.output_source = None
        self.output_value = 0.
        self.leg_strides = (VisibleLegStride(), VisibleLegStride())
        self.last_side_view = -math.inf
        self.profile_time = self.profile_cue = None
        self.profile_value = 0.
        self._reset_bilateral()

    def _reset_bilateral(self):
        self.phase = 0
        self.last_edge = self.last_t = None
        self.value = self.goal = 0.
        self.motion = StrideMotion(self.c.length, self.c.quiet_rate)
        self.quiet_since = None
        self.previous_interval = None
        self.turned = None
        self.hip_width = self.shoulder_width = None
        self.reversals = StrideReversals()
        self.lifts = LiftRhythm()
        self.flexion = LiftRhythm()
        self.cue = None
        self.scale = 1.
        self.last_partial = -math.inf
        self.previous_sides = None
        self.side_order = 1
        self.labels_swapped = False
        self.reason = "waiting_for_steps"

    def update_from_pose(self, t, sample, points, min_score):
        """Use a confirmed player's current landmarks to continue through far-leg loss."""
        if points is None or not math.isfinite(t):
            self.reset()
            self.reason = "missing_observation" if math.isfinite(t) else "invalid_time"
            return 0.
        if self.profile_time is not None and not 0. <= t-self.profile_time <= .20:
            self.reset()
        steps_before = self.steps
        partial_gap = (sample is None and self.last_t is not None and 0. <= t-self.last_t <= .15)
        if partial_gap:
            # The far leg may blink out between two good frames. Its absence is
            # not a step. Keep the cadence clock only across a short interruption.
            self.reason = "missing_observation"
            primary = 0.
        else:
            primary = self.update(t, sample)
            if self.labels_swapped:
                # Keep the foot's history when the pose model exchanges its labels.
                self.leg_strides = self.leg_strides[::-1]
                self.feet = AlternatingFeet()
        if primary > .05:
            self.last_primary_walk = t
        spans = ((5, 11, self.c.shoulder), (0, 6, self.c.hip_span))
        side_view = any(width and min(points[i][2], points[j][2]) >= min_score and
                        abs(points[i][0]-points[j][0]) < .80*abs(width)*self.scale
                        for i, j, width in spans)
        if side_view or sample is None or self.turned:
            self.last_side_view = t

        best = 0.
        previous_source, self.profile_cue = self.profile_cue, None
        source = None
        dt = max(0., min(.20, t-self.profile_time)) if self.profile_time is not None else 0.
        self.profile_time = t
        # update() keeps last_t across a brief overestimate during an active walk.
        brief_leg_gap = self.reason == "leg_length" and self.last_t is not None
        for side, detector in enumerate(self.leg_strides):
            if brief_leg_gap:
                continue
            start = 6*side
            interval = detector.update(t, points[start:start+6], min_score, self.c.length)
            if (partial_gap and t-self.last_t <= .10 and detector.last_seen == t and
                    detector.last_lift is not None and t-detector.last_lift <= .15):
                # A measured lift on the visible foot confirms the current stride
                # while its partner blinks out for a handful of frames.
                primary = self.value
            if interval is None or t-self.last_side_view > .6 or self.reason in ("standing_height", "leg_length"):
                continue
            target = self._cadence_target(interval)
            if target > best:
                best, source = target, ("left_leg_lift", "right_leg_lift")[side]
        if sample is None and all(detector.last_seen != t for detector in self.leg_strides):
            self.reset()
            self.reason = "missing_observation"
            return 0.
        if sample is not None and self.reason not in ("leg_length", "standing_height"):
            interval = self.feet.update(t, points, min_score, self.c.length*self.scale,
                                        self.c.slow_interval, t-self.last_primary_walk < .80)
            if interval is not None:
                target = self._cadence_target(interval)
                if target > best:
                    best, source = target, "alternating_feet"
        elif self.reason in ("leg_length", "standing_height") and not brief_leg_gap:
            self.feet = AlternatingFeet()
        planted_since = self.contact.planted_since
        swapped = self.labels_swapped and not partial_gap
        length = self.c.length*self.scale
        walking = self.output_value > .05 and self.output_source != "first_step"
        planted = self.contact.update(t, points, min_score, length, swapped, walking)
        if swapped or sample is None or self.reason in ("leg_length", "standing_height"):
            if not brief_leg_gap:
                self.shoe_steps.reset()
        elif self.shoe_steps.update(t, self.contact.travel, length, self.c.slow_interval) and not best:
            best, source = .40*self.cap, "shoe_step_pair"
        self.profile_value = (self.profile_value+(best-self.profile_value)*(1.-math.exp(-dt/.07))
                              if best else 0.)
        taking_over = self.goal == 0. or partial_gap or (previous_source and primary < .34*self.cap)
        if self.profile_value > primary and taking_over:
            self.profile_cue = source
            value = self.profile_value
        else:
            source = "recent_foot_lift" if partial_gap and primary > 0. else self.cue
            value = primary

        pivot_ended = self.pivot.update(t, points, min_score, length, swapped, self.leg_strides,
                                        self.contact.travel)
        if pivot_ended:
            # A step used to reposition a shoe cannot start walking after the turn.
            self.steps = steps_before
            self.contact = FootContact()
            self.shoe_steps.reset()
            self._reset_walking()
            return 0.
        if self.pivot.started is not None:
            self.steps = steps_before
            self.profile_cue = None
            source, value = "pivoting", 0.
        elif planted:
            self.profile_cue = None
            if value > 0.:
                source, value = "planted_feet", 0.
        elif planted_since is not None and t-planted_since >= 1.0:
            # Hip and knee motion observed during a sustained stand cannot supply
            # the cadence for the next walk. Start measuring that stride afresh.
            self._reset_walking()
            return 0.

        if self._first_step_active(t, length, sample is not None, planted, swapped) and value < .24*self.cap:
            self.profile_cue = None
            source, value = "first_step", .24*self.cap

        # Different cues can estimate different cadences on the same frame.
        # Ease only an active handover. A stop or a lost frame goes straight to zero.
        if value > 0. and self.output_value > 0.:
            if source != self.output_source:
                self.handover_until = t+.16
            if t < self.handover_until:
                limit = 4.*self.cap*dt
                value = min(self.output_value+limit, max(self.output_value-limit, value))
        else:
            self.handover_until = -math.inf
        if value > .05 and source != "first_step":
            self.pivot.last_walk = t
        value *= self.contact.braking
        self.output_source, self.output_value = source, value
        return value

    def confirmed_step_at(self, t):
        """A new measured footfall on this frame, across the supported walking views."""
        return (self.output_value > 0. and (
            (self.last_edge == t and self.previous_interval is not None) or
            (self.feet.last_edge == t and self.feet.streak >= 2) or
            (self.shoe_steps.last_step == t and self.shoe_steps.paired) or
            any(leg.last_lift == t and leg.interval is not None for leg in self.leg_strides)))

    def _first_step_active(self, t, length, observed, planted, swapped):
        # A low-speed lead-in while we wait for cadence. The opposite foot
        # must support the body and a pivot or lost observation cancels it.
        if (not observed or planted or swapped or self.pivot.started is not None or
                self.pivot.turn_since is not None or t-self.pivot.last_turn <= .30 or
                t-self.pivot.last_settled <= .55 or self.reason in ("leg_length", "standing_height")):
            self.first_step_until = -math.inf
            if planted or swapped:
                self.first_step_side = None
            return False
        if t-self.pivot.last_walk <= .18:
            self.first_step_until = -math.inf
            return False
        for side, shoe in enumerate(self.contact.shoes):
            support = self.contact.shoes[1-side].recent_travel
            if (side != self.first_step_side and shoe.lifting and
                    support is not None and support < .022*length):
                self.first_step_side = side
                self.first_step_until = t+min(.56, .78*self.c.slow_interval)
                break
        return t < self.first_step_until

    def _cadence_target(self, interval):
        speed = (self.c.slow_interval-interval)/(self.c.slow_interval-self.c.normal_interval)
        return self.cap*(.40+.60*min(1., max(0., speed)))

    def update(self, t, sample):
        self.labels_swapped = False
        c = self.c
        if sample is None or not math.isfinite(t):
            self._reset_bilateral()
            self.reason = "missing_observation" if sample is None else "invalid_time"
            return 0.
        if self.last_t is not None and (t < self.last_t or t-self.last_t > .20):
            self._reset_bilateral()
        dt = t-self.last_t if self.last_t is not None else 0.
        if c.torso_height and len(sample) > 8 and np.isfinite(sample[8]):
            # Compensate for changing camera distance without deriving scale from bent knees.
            torso_scale = sample[8]/c.torso_height
            if torso_scale > 0.:
                # A foreshortened torso in profile must not make full-length legs
                # implausibly large. Shortening bent legs cannot shrink this reference.
                torso_scale = max(torso_scale, math.sqrt(torso_scale*sample[4]/c.length))
            scale = float(np.clip(torso_scale, .65, 1.6))
            alpha = 1.-math.exp(-dt/.20) if self.last_t is not None else 1.
            self.scale += alpha*(scale-self.scale)
        scale = self.scale / min(1.06, max(.94, self.scale))
        length = c.length*scale
        too_low = sample[2] < (c.height-.23*c.length)*scale
        if too_low or not .72*length <= sample[4] <= 1.30*length:
            # A briefly occluded far leg can make the measured leg longer for a
            # frame. Reject its input, but time the next step from the last good
            # frame if the player was already walking upright.
            brief_overestimate = (not too_low and 1.30*length < sample[4] <= 1.40*length
                                  and (self.goal > 0. or 0. <= t-self.pivot.last_walk <= .10)
                                  and self.last_t is not None
                                  and 0. <= t-self.last_t <= .10)
            if not brief_overestimate:
                self._reset_bilateral()
            self.reason = "standing_height" if too_low else "leg_length"
            return 0.
        if len(sample) >= 8:
            # In profile RTMW can exchange both leg labels between frames.
            # Compare only signed bilateral measurements visible on both frames.
            signed = [0, 1, 6, 7, 3, 5]
            if len(sample) >= 10:
                signed.append(9)
            sides = sample[signed]*self.side_order/length
            if self.previous_sides is not None and np.isfinite(sides[5]) == np.isfinite(self.previous_sides[5]):
                valid = np.isfinite(sides) & np.isfinite(self.previous_sides)
                old, new = self.previous_sides[valid], sides[valid]
                same = np.linalg.norm(new-old)
                if same > max(.065, 2.5*dt) and np.linalg.norm(new+old) < .4*same:
                    self.labels_swapped = True
                    self.side_order *= -1
                    sides = -sides
            self.previous_sides = sides
            if self.side_order < 0:
                sample = sample.copy()
                sample[signed] *= -1
        single_hip = len(sample) > 5 and not np.isfinite(sample[5])
        if single_hip:
            # Calibrated front-view offsets need two hips. Use successive lifts instead.
            span = reference = 0.
        elif c.shoulder is not None and np.isfinite(sample[3]):
            span, reference = sample[3]/scale, c.shoulder
        elif c.hip_span is not None and len(sample)>5:
            span, reference = sample[5]/scale, c.hip_span
        else:
            self._reset_bilateral()
            self.reason = "missing_orientation_reference"
            return 0.
        if t == self.last_t:
            return self.value
        self.last_t = t
        # A narrow or reversed span selects an orientation-independent stride signal.
        tolerance = max(.065*c.length, min(.20*c.length, .36*abs(reference)))
        different_view = abs(span-reference) > tolerance*(.75 if self.turned else 1.)
        if single_hip or not np.isfinite(sample[0]) or (len(sample) >= 8 and not np.isfinite(sample[6])):
            self.last_partial = t
        turned = different_view or t-self.last_partial < .60
        hip_width = sample[5]/length if len(sample)>5 else span/c.length
        alpha = 1.-math.exp(-dt/.20)
        pivoting = True
        if np.isfinite(sample[3]):
            shoulder = sample[3]/length
            if self.shoulder_width is not None:
                pivoting = abs(shoulder-self.shoulder_width) > .065
                self.shoulder_width += (shoulder-self.shoulder_width)*alpha
            else:
                self.shoulder_width = shoulder
        else:
            self.shoulder_width = None
        if not single_hip:
            if self.hip_width is None:
                self.hip_width = hip_width
            pivoting = abs(hip_width-self.hip_width) > .04
            self.hip_width += (hip_width-self.hip_width)*alpha
        sign, still = 0, False
        if len(sample) >= 8:
            sign, still = self.reversals.update(t, dt, sample, length, max(.04, 1.8*c.threshold), pivoting)
        elif turned:
            self._reset_bilateral()
            self.reason = "missing_stride_channels"
            return 0.
        cue = "stride_reversals" if turned else "calibrated_axis"
        rhythm_interval = None
        bend_edge, bending = 0, False
        max_interval = min(1.4, 1.65*c.slow_interval)
        if len(sample) >= 8:
            # Remove the knee contribution from the blended foot signal. The hip
            # offset cancels, including on frames where only one hip was visible.
            bend = (sample[7]-sample[1])/(.75*length)
            bend_edge, bending = self.flexion.update(t, bend, max(.065, 2*c.threshold),
                                                     max_interval, min_reversals=4)
        if not turned:
            coords = sample[c.channel:c.channel+2]
            if len(coords) != 2:
                self._reset_bilateral()
                self.reason = "missing_calibrated_channel"
                return 0.
            signal = ((coords/scale-c.center)@c.axis)/c.length
            sign = 1 if signal > c.threshold else -1 if signal < -c.threshold else 0
            if len(sample) >= 8:
                height = .5*(sample[1]+sample[7])/length
                edge, rhythm = self.lifts.update(t, height, max(.075, 2*c.threshold), max_interval)
                if rhythm and (self.cue == "vertical_lifts" or (edge and self.goal == 0.)):
                    cue = "vertical_lifts"
                    sign = edge
                    rhythm_interval = self.lifts.interval
        elif self.turned is not True:
            self.lifts = LiftRhythm()
        if bending and (self.cue == "knee_flexion" or
                        (bend_edge and self.goal == 0. and rhythm_interval is None)):
            cue, sign, rhythm_interval = "knee_flexion", bend_edge, self.flexion.interval
        if self.cue is not None and self.cue != cue:
            # Switching cues cannot create an edge or measure a mixed-cue cadence.
            self.phase = sign
            self.previous_interval = None
            if rhythm_interval is not None:
                # The confirming edge already has a measured same-cue interval.
                self.phase = -sign
                self.last_edge = t-rhythm_interval
            elif self.goal == 0.:
                self.last_edge = None
            self.motion = StrideMotion(c.length, c.quiet_rate)
            self.quiet_since = None
        self.turned = bool(turned)
        self.cue = cue
        rate = self.motion.update(t,sample/scale) if c.quiet_rate is not None and not turned else None
        timeout = min(1.5, max(self.stop, 1.3*c.slow_interval))
        self.reason = "waiting_for_steps"
        if self.last_edge is not None and t-self.last_edge > timeout:
            self.reason = "step_timeout"
            self.goal = self.value = 0.
            self.previous_interval = None
            # The output expires on time. A measured late reversal can still finish
            # a slow step while the player has kept moving between its two endpoints.
            if not turned or t-self.last_edge > min(1.6, 2*c.slow_interval):
                self.last_edge = None
        if turned and still:
            self.reason = "stationary_in_turn_mode"
            self.goal = self.value = 0.
            if t-self.reversals.last_motion > self.reversals.rest_reset_seconds:
                self.phase = 0
                self.last_edge = self.previous_interval = None
            return 0.
        activity = None if turned else self.motion.activity
        if activity is not None:
            if activity <= c.quiet_rate and self.quiet_since is None:
                self.quiet_since = t
            elif activity > 1.25*c.quiet_rate:
                self.quiet_since = None
            if self.quiet_since is not None and t-self.quiet_since >= .16:
                self.reason = "low_stride_activity"
                self.goal = self.value = 0.
                self.last_edge = self.previous_interval = None
                self.phase = 0
                return 0.
        if sign and sign != self.phase:
            interval = None if self.last_edge is None else t-self.last_edge
            if interval is None or interval >= .16:
                self.phase, self.last_edge = sign, t
                if interval is not None:
                    self.steps += 1
                    # A full left/right pair removes the short-long timing from
                    # a slightly asymmetric stance without counting extra steps.
                    # The initial side can be observed halfway through a step.
                    # Start at walking speed until two alternating intervals are available.
                    self.goal = self.cap*.40 if self.previous_interval is None else self._cadence_target(
                        .5*(interval+self.previous_interval))
                    self.previous_interval = interval
        if self.goal > 0.:
            self.reason = "walking"
        target = self.goal
        if target and c.motion_weight and rate is not None:
            effort = (rate-c.slow_motion)/(c.normal_motion-c.slow_motion)
            motion_target = self.cap*(.40+.60*min(1.,max(0.,effort)))
            target += c.motion_weight*(motion_target-target)
        self.value += (target-self.value)*(1-math.exp(-dt/.07))
        return self.value
