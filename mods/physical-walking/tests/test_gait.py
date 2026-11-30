import math
import unittest
import numpy as np
from locomotion.gait import Calibration, Gait, observation


def skeleton(t, hz=0., lift=False):
    # Two short slides in opposite directions per cycle. Symmetric squat optional.
    stride=18*math.sin(t*hz*2*math.pi)
    squat=35 if lift else 0
    p=[]
    for side in (-1,1):
        x=140+side*16
        p.extend(((x,100+squat,1.), (x+side*stride*.3,155+squat/2,1.),
                  (x+side*stride,220,1.), (x+side*stride+5,221,1.),
                  (x+side*stride-3,219,1.), (x-side*2,50+squat,1.)))
    return p


def collect(hz):
    return [(i/30,observation(skeleton(i/30,hz),.35)) for i in range(180)]


class GaitTests(unittest.TestCase):
    def setUp(self):
        self.cal=Calibration.fit([collect(0),collect(.75),collect(1.4)])

    def run_gait(self,hz):
        g=Gait(self.cal)
        return g,[g.update(t,s) for t,s in collect(hz)]

    def test_idle_and_one_shift(self):
        g,values=self.run_gait(0)
        self.assertEqual(max(values),0)
        for i in range(60):
            self.assertEqual(g.update(6+i/30,observation(skeleton(.16,1),.35)),0)

    def test_two_speeds_and_missing(self):
        _,slow=self.run_gait(.75);g,fast=self.run_gait(1.4)
        self.assertGreater(np.mean(fast[60:]),np.mean(slow[60:])+.15)
        self.assertEqual(g.update(6,None),0)
        self.assertEqual(g.update(6.04,observation(skeleton(.2,1),.35)),0)

    def test_active_stride_recovers_after_one_bad_leg_estimate(self):
        gait, values = self.run_gait(1.4)
        self.assertGreater(values[-1], .2)
        bad = observation(skeleton(6., 1.4), .35)
        bad[8] = np.nan  # Fixed distance, with no torso scale estimate.
        bad[4] = 1.32*self.cal.length
        self.assertEqual(gait.update(6., bad), 0.)
        good = observation(skeleton(6.04, 1.4), .35)
        self.assertGreater(gait.update(6.04, good), .2)

    def test_persistent_or_extreme_leg_estimates_reset_stride(self):
        for frames, ratio in (((6., 6.04, 6.08, 6.12), 1.32), ((6.,), 1.60)):
            with self.subTest(ratio=ratio):
                gait, _ = self.run_gait(1.4)
                for t in frames:
                    bad = observation(skeleton(t, 1.4), .35)
                    bad[8] = np.nan
                    bad[4] = ratio*self.cal.length
                    self.assertEqual(gait.update(t, bad), 0.)
                t = frames[-1]+.03
                self.assertEqual(gait.update(t, observation(skeleton(t, 1.4), .35)), 0.)

    def test_brief_bad_measurement_preserves_confirmed_side_stride(self):
        gait = Gait(self.cal)
        points = skeleton(0.)
        sample = observation(points, .35)
        sample[8] = np.nan
        gait.update_from_pose(10., sample, points, .35)
        # Side-on walking can run entirely on shoe alternation.
        gait.goal = 0.
        gait.pivot.last_walk = 10.
        gait.feet.streak = 3
        gait.shoe_steps.paired = True
        sample[4] = 1.33*self.cal.length
        self.assertEqual(gait.update_from_pose(10.04, sample, points, .35), 0.)
        self.assertEqual(gait.feet.streak, 3)
        self.assertTrue(gait.shoe_steps.paired)
        self.assertEqual(gait.update_from_pose(10.12, sample, points, .35), 0.)
        self.assertEqual(gait.feet.streak, 0)
        self.assertFalse(gait.shoe_steps.paired)

    def test_leg_lift_cannot_override_rejected_body_measurement(self):
        from unittest.mock import patch
        gait = Gait(self.cal)
        points = skeleton(0., 1.4)
        sample = observation(points, .35)
        sample[8] = np.nan
        sample[4] = 1.32*self.cal.length
        gait.last_side_view = 0.
        gait.update_from_pose(0., sample, points, .35)
        with patch.object(type(gait.leg_strides[0]), "update", return_value=.4):
            self.assertEqual(gait.update_from_pose(.04, sample, points, .35), 0.)

    def test_intermediate_cadences_produce_intermediate_speeds(self):
        speeds = [float(np.mean(self.run_gait(hz)[1][60:])) for hz in (.75,.9,1.1,1.4)]
        for slower, faster in zip(speeds, speeds[1:]):
            self.assertGreater(faster, slower+.06)

    def test_squat_stop_and_timestamp(self):
        g,_=self.run_gait(1.4)
        self.assertEqual(g.update(6,observation(skeleton(0,lift=True),.35)),0)
        g,_=self.run_gait(1.4)
        self.assertEqual(g.update(10,observation(skeleton(0),.35)),0)
        for i in range(30):
            self.assertEqual(g.update(10+i/30,observation(skeleton(0),.35)),0)
        g,_=self.run_gait(1.4)
        for i in range(60):
            v=g.update(6+i/30,observation(skeleton(0),.35))
        self.assertEqual(v,0)

    def test_noise_and_hidden_ankle(self):
        g=Gait(self.cal);rng=np.random.default_rng(2)
        for i in range(1800):
            p=np.asarray(skeleton(0.));p[:,:2]+=rng.normal(0,.3,(12,2))
            self.assertEqual(g.update(i/30,observation(p,.35)),0)
        p[8,2]=0.
        self.assertIsNotNone(observation(p,.35))  # heel and toe still locate the foot
        p[9,2]=0.
        self.assertIsNone(observation(p,.35))

    def test_similar_paces_still_give_a_speed_range(self):
        c=Calibration.fit([collect(0),collect(.75),collect(.75)])
        self.assertGreater(c.slow_interval, c.normal_interval*1.15)
        self.assertAlmostEqual(c.normal_interval, .5/.75, delta=.05)

    def test_small_march_in_shifted_stance(self):
        still = collect(0)
        def march(hz, offset):
            frames = []
            for i in range(180):
                t = i/30
                pose = np.array(skeleton(0.))
                pose[[2,3,4,8,9,10],0] += np.array([1,1,1,-1,-1,-1])*12
                pose[2:5,1] += offset - 2.7*max(0., math.sin(t*hz*2*math.pi))
                pose[8:11,1] -= 2.7*max(0., -math.sin(t*hz*2*math.pi))
                pose[[5,11],2] = 0
                frames.append((t,observation(pose,.35)))
            return frames
        slow, normal = march(.75, 3), march(1.3, 3)
        c = Calibration.fit([still, slow, normal])
        self.assertLess(c.threshold, .03)
        speeds = []
        for phase in (slow, normal):
            g = Gait(c)
            speeds.append(np.mean([g.update(t,v) for t,v in phase][60:]))
        self.assertGreater(speeds[0], .25)
        self.assertGreater(speeds[1], speeds[0]+.15)

    def test_one_visible_pace_and_no_fake_walking(self):
        for phases in ((collect(0),collect(0),collect(1.2)),(collect(0),collect(.8),collect(0))):
            c = Calibration.fit(phases)
            self.assertGreater(c.slow_interval,c.normal_interval)
        with self.assertRaises(ValueError):
            Calibration.fit([collect(0)]*3)
        rng = np.random.default_rng(7)
        def noise():
            rows = []
            for t, _ in collect(0):
                pose = np.array(skeleton(0.))
                pose[:,:2] += rng.normal(0,.35,(12,2))
                rows.append((t,observation(pose,.35)))
            return rows
        with self.assertRaises(ValueError):
            Calibration.fit([noise(),noise(),noise()])

    def test_legacy_profile_with_shoulders(self):
        old_phases = [[(t,p[:5]) for t,p in collect(hz)] for hz in (0,.75,1.4)]
        fitted = Calibration.fit(old_phases)
        # Profiles written by the original release contain only these fields.
        fields = {name: getattr(fitted,name) for name in (
            "center","axis","length","height","shoulder","threshold","slow_interval","normal_interval")}
        legacy = Gait(Calibration(**fields))
        values = [legacy.update(t,p[:5]) for t,p in collect(1.4)]
        self.assertGreater(max(values), .6)
        p = np.array(skeleton(.2,1.4))
        p[[5,11],2] = 0
        self.assertEqual(legacy.update(6,observation(p,.35)), 0)

    def test_knee_rhythm_and_stride_size_at_the_same_cadence(self):
        def march(amount):
            data = []
            for frame in range(240):
                t = frame/30.
                pose = np.asarray(skeleton(0.))
                # Small feet movement is cancelled in the old blended signal.
                # Knees still alternate cleanly, as in a front-facing shuffle.
                for base, side in ((0,1), (6,-1)):
                    excursion = amount * side * math.sin(t*2*math.pi*.8)
                    pose[base+1,1] += excursion
                    pose[base+2:base+5,1] -= excursion/3.
                data.append((t, observation(pose,.35)))
            return data
        still, slow, normal = collect(0), march(5.), march(11.)
        c = Calibration.fit([still,slow,normal])
        self.assertEqual(c.channel,6)
        medians = []
        for phase in (slow,normal):
            g=Gait(c)
            values=[g.update(t,p) for t,p in phase]
            self.assertGreaterEqual(g.steps,10)
            medians.append(np.median(values[45:]))
        self.assertGreater(medians[1],medians[0]+.2)
        idle=Gait(c)
        self.assertFalse(any(idle.update(t,p) for t,p in still))
        stopped=[g.update(8+t,p) for t,p in still]
        self.assertEqual(max(stopped[15:]),0.)

    def test_duplicate_timestamps_preserve_gait_and_calibration(self):
        phases = [collect(hz) for hz in (0., .75, 1.4)]
        # A Windows clock tick used to contain two distinct camera frames.
        repeated = [[frame for i, frame in enumerate(phase)
                     for _ in range(2 if i % 20 == 7 else 1)] for phase in phases]
        fitted = Calibration.fit(repeated)
        self.assertAlmostEqual(fitted.normal_interval, self.cal.normal_interval)
        self.assertAlmostEqual(fitted.slow_interval, self.cal.slow_interval)
        ref, gait = Gait(self.cal), Gait(self.cal)
        for t, sample in phases[-1]:
            value = ref.update(t, sample)
            self.assertAlmostEqual(gait.update(t, sample), value)
            self.assertAlmostEqual(gait.update(t, sample), value)
            self.assertEqual(gait.steps, ref.steps)
        self.assertGreater(gait.value, .6)
        self.assertEqual(gait.update(t, None), 0.)

    def test_first_partial_step_does_not_set_top_speed(self):
        from dataclasses import replace
        gait = Gait(replace(self.cal, motion_weight=0.))
        for t, sample in collect(.75):
            gait.update(t, sample)
            if gait.steps:
                break
        self.assertEqual(gait.steps, 1)
        self.assertAlmostEqual(gait.goal, .4*gait.cap)

    def test_knee_flexion_when_foot_and_thigh_lifts_cancel(self):
        from dataclasses import replace
        gait = Gait(replace(self.cal, channel=6, axis=[1.,0.], center=[-25.,0.]))
        values = []
        cues = []
        for i in range(360):
            t = i/60
            points = np.asarray(skeleton(0.))
            for base,side in ((0,1),(6,-1)):
                bend = side*7*math.sin(t*2*math.pi*1.1) if t < 4 else 0.
                points[base+1,1] += bend
                points[base+2:base+5,1] -= (5/3)*bend
            values.append(gait.update(t,observation(points,.35)))
            cues.append(gait.cue)
        self.assertIn("knee_flexion", cues)
        self.assertGreater(np.mean(values[140:230]),.3)
        self.assertEqual(max(values[-50:]),0.)

    def test_vertical_march_with_horizontal_calibration(self):
        from dataclasses import replace
        cal = replace(self.cal, channel=6, axis=[1.,0.], center=[-25.,0.])
        gait = Gait(cal)
        values = []
        for i in range(300):
            t = i/60
            points = np.array(skeleton(0.))
            # Both knees remain on one side of the calibrated horizontal threshold.
            for base,side in ((0,1),(6,-1)):
                lift = 22*max(0.,side*math.sin(t*2*math.pi*1.2)) if t<4 else 0.
                points[base+1:base+5,1] -= lift
            values.append(gait.update(t,observation(points,.35)))
        self.assertGreater(np.mean(values[100:230]),.35)
        self.assertEqual(max(values[-15:]),0.)
        for i in range(240):
            points = np.array(skeleton(0.))
            # Repeated parallel motion and a single alternating lift cannot start walking.
            points[[1,2,3,4,7,8,9,10],1] -= 10*math.sin(i/12)
            if 80 < i < 105:
                points[1:5,1] -= 20
            self.assertEqual(gait.update(5+i/60,observation(points,.35)),0.)

    def test_step_intervals_do_not_bridge_occlusions(self):
        from locomotion.gait import cadence
        # Each separate sighting is a single stationary side of the stride.
        times = np.repeat(np.arange(8.), 4) + np.tile(np.arange(4)/30., 8)
        levels = np.repeat([1,-1]*4,4)
        self.assertIsNone(cadence(times, levels, 0., .25))
