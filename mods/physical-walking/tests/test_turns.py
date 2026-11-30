import math
import unittest

import numpy as np

from locomotion.gait import Calibration, Gait, observation
from locomotion.pose import PlayerFraming


def pose(t, yaw, hz=0., center=340., scale=1., hide_foot=False):
    """Project a standing player with a staggered stance and alternating lifts."""
    points = []
    for side in (-1, 1):
        phase = side*math.sin(t*hz*2*math.pi)
        lift = max(0., phase)*13.
        leg = [(side*17, 170, 0), (side*16, 231-lift, 12*phase),
               (side*22, 293-lift, side*7+18*phase), (side*22, 295-lift, side*7+18*phase+9),
               (side*22, 293-lift, side*7+18*phase-4), (side*31, 91, 0)]
        for i,(x,y,z) in enumerate(leg):
            px = x*math.cos(yaw)+z*math.sin(yaw)
            depth = z*math.cos(yaw)-x*math.sin(yaw)
            py = y+.12*depth
            confidence = 0. if hide_foot and side==1 and i in (2,3,4) else 1.
            points.append((center+px*scale, 170+scale*(py-170), confidence))
    return points


def phase(hz, yaw=0., scale=1., hide_foot=False):
    return [(i/60, observation(pose(i/60,yaw,hz,scale=scale,hide_foot=hide_foot),
                                .35,allow_partial=True)) for i in range(420)]


class TurnTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.cal = Calibration.fit([phase(hz) for hz in (0.,.75,1.25)])

    def test_walk_at_new_headings_and_distances(self):
        for angle in (45,90,135,180,225,270,315):
            for scale in (.8,1.25):
                with self.subTest(angle=angle,scale=scale):
                    means = []
                    for hz in (.75,1.25):
                        gait = Gait(self.cal)
                        values = [gait.update(t,s) for t,s in phase(hz,math.radians(angle),scale)]
                        self.assertGreaterEqual(gait.steps, 6)
                        means.append(np.mean(values[120:]))
                    self.assertGreater(means[0],.23)
                    self.assertGreater(means[1],means[0]+.12)

    def test_pivot_shift_and_march_without_rearming(self):
        gait = Gait(self.cal)
        for i in range(540):
            t = i/60
            yaw = 2*math.pi*min(t/4.,1.) - math.pi/2*min(max(t-4.,0.)/3.,1.)
            points = pose(t,yaw,center=330+20*t,scale=1.+.2*math.sin(t))
            self.assertEqual(gait.update(t,observation(points,.35)),0.)
        values = [gait.update(9+t,s) for t,s in phase(1.1,-math.pi/2,hide_foot=True)]
        self.assertGreater(np.mean(values[90:]), .4)
        self.assertEqual(gait.update(16,None), 0.)

    def test_repositioning_each_shoe_during_a_pivot_sends_zero(self):
        for direction in (-1, 1):
            with self.subTest(direction=direction):
                gait = Gait(self.cal)
                values = []
                for i in range(510):
                    t = i/60
                    elapsed = max(0., min(4., t-1.5))
                    angle = direction*(.9+1.55*elapsed)
                    hz = 1.2 if t >= 6.8 else 0.
                    points = np.array(pose(t, angle, hz))
                    if t < 6.8:
                        # One shoe pivots to its new heading while the other
                        # stays planted. They take turns catching up to the body.
                        for side, offset in ((0, 0.), (6, .40)):
                            cycle = max(0., elapsed-offset)/.80
                            steps = math.floor(cycle)
                            progress = min(1., (cycle-steps)/.42)
                            landed = max(0., min(4., offset+(steps-1+progress)*.80))
                            shoe_angle = direction*(.9+1.55*landed)
                            points[side+2:side+5] = pose(t, shoe_angle)[side+2:side+5]
                    sample = observation(points, .35, allow_partial=True)
                    values.append(gait.update_from_pose(t, sample, points, .35))
                self.assertEqual(max(values[:408]), 0.)
                self.assertGreater(np.mean(values[-50:]), .3)

    def test_shoe_adjustments_during_side_on_shoulder_sweep_stay_neutral(self):
        for first in (0, 6):
            with self.subTest(first=first):
                gait = Gait(self.cal)
                for i in range(240):
                    t = i/60
                    points = np.array(pose(0, 0.))
                    spin = np.clip((t-.4)/.2, 0., 1.)
                    sweep = np.clip((t-.65)/1.55, 0., 1.)
                    for side in (0, 6):
                        # Turn the shoes, then reposition them one at a time.
                        points[side+2, 0] += 12*spin
                        points[side+3, 0] += 22*spin
                        onset = 1.38 if side == first else 1.78
                        points[side+2:side+5, 0] += 18*np.clip((t-onset)/.18, 0., 1.)
                    points[5, 0] += 28*sweep
                    points[11, 0] -= 28*sweep
                    if .7 <= t < 1.86:
                        points[6-first, 2] = .15
                    sample = observation(points, .35, allow_partial=True)
                    self.assertEqual(gait.update_from_pose(t, sample, points, .35), 0.)
                self.assertIsNone(gait.pivot.started)

    def test_measured_lifts_can_end_a_settling_pivot(self):
        # A pair of lifts on one leg establishes a one-second cycle. The
        # partner's lift must be recent, inside this turn and on a different beat.
        for side in (0, 1):
            gait = Gait(self.cal)
            pivot = gait.pivot
            pivot.started, pivot.last_turn = 1., 2.4
            leg, partner = gait.leg_strides[side], gait.leg_strides[1-side]
            leg.last_lift, leg.interval = 2.12, 1.
            for other_lift, expected in ((None, False), (.92, False), (2.15, False), (2.55, True)):
                partner.last_lift = other_lift
                self.assertEqual(pivot._stepping(2.6, gait.leg_strides, True), expected)
            self.assertFalse(pivot._stepping(3., gait.leg_strides, True))

    def test_march_can_begin_while_still_turning(self):
        for direction in (-1, 1):
            with self.subTest(direction=direction):
                gait = Gait(self.cal)
                values = []
                for i in range(390):
                    t = i/60
                    yaw = direction*(.75+max(0., t-1.)*1.55)
                    points = pose(t, yaw, 1.25 if t >= 3. else 0.)
                    sample = observation(points, .35, allow_partial=True)
                    values.append(gait.update_from_pose(t, sample, points, .35))
                self.assertEqual(max(values[:180]), 0.)
                self.assertGreater(np.mean(values[-90:]), .35)

    def test_marching_through_a_full_turn(self):
        for direction in (-1, 1):
            gait = Gait(self.cal)
            for i in range(480):
                t = i/60
                yaw = direction*t*2*math.pi/8.
                value = gait.update(t, observation(pose(t,yaw,1.25),.35))
                if t > 1.5:
                    self.assertGreater(value,.10)
            self.assertGreaterEqual(gait.steps, 15)

    def test_profile_label_swaps_do_not_walk(self):
        gait = Gait(self.cal)
        for i in range(300):
            points = np.array(pose(i/60,math.pi/2,0.))
            if (i//13) % 2:
                points = np.roll(points,6,axis=0)
            self.assertEqual(gait.update(i/60,observation(points,.35)),0.)
        self.assertEqual(gait.steps, 0)

    def test_each_frame_can_change_hip_visibility(self):
        from locomotion.gait import StrideReversals
        for frequency in (0., 1.1):
            stride = StrideReversals()
            edges = []
            for i in range(270):
                t = i/60
                points = np.asarray(pose(t,math.pi/2,frequency))
                points[:6,1] += 18.
                if i % 2:
                    points[0,2] = .1
                sample = observation(points,.35,allow_partial=True)
                sign, _ = stride.update(t,1/60,sample,self.cal.length,.045,False)
                if sign:
                    edges.append(sign)
            if frequency:
                self.assertGreaterEqual(len(edges), 7)
            else:
                self.assertEqual(edges, [])

    def test_slow_measured_reversal_after_output_timeout(self):
        from dataclasses import replace
        gait = Gait(replace(self.cal, slow_interval=.67, normal_interval=.48))
        values = [gait.update(t,s) for t,s in phase(.48,math.pi)]
        self.assertGreaterEqual(gait.steps,3)
        self.assertGreater(max(values[200:]),.25)
        for t,s in phase(0.,math.pi)[:60]:
            value = gait.update(7+t,s)
            if t > .5:
                self.assertEqual(value,0.)
        self.assertEqual(gait.update(8,None),0.)

    def test_occluded_knee_with_visible_feet(self):
        for knee in (1,7):
            for hz in (0.,1.1):
                gait = Gait(self.cal)
                values = []
                for i in range(240):
                    points = np.array(pose(i/30,math.pi/2,hz))
                    if 30 <= i < 200 and i % 12 < 10:
                        points[knee,2] = .1
                        self.assertIsNone(observation(points,.35))
                    sample = observation(points,.35,allow_partial=True)
                    self.assertIsNotNone(sample)
                    values.append(gait.update(i/30,sample))
                if hz:
                    self.assertGreater(np.mean(values[60:190]),.35)
                else:
                    self.assertEqual(max(values),0.)
            points = np.array(pose(0,math.pi/2,1.1))
            points[knee,2] = .1
            points[2:5,2] = 0.
            self.assertIsNone(observation(points,.35,allow_partial=True))

    def test_hidden_hip_during_turns_and_marching(self):
        for hip in (0, 6):
            for walking in (False, True):
                gait = Gait(self.cal)
                fr = PlayerFraming([.1, .1, .85, .85])
                values = []
                for i in range(310):
                    t = i/60
                    yaw = min(t, 1.6) if walking else math.pi*(1-math.cos(t*1.2))/2
                    points = np.asarray(pose(t, yaw, 1.25 if walking else 0., center=330+8*t))
                    if i > 20 and i % 35 < 27:
                        points[hip] = [-5000, 4000, .1]
                        self.assertIsNone(observation(points,.35))
                    sample = observation(points,.35,allow_partial=True)
                    ok = fr.advance(t,points,(400,800),.35,sample)
                    values.append(gait.update(t,sample if ok else None))
                if walking:
                    self.assertGreater(np.mean(values[120:]),.35)
                else:
                    self.assertEqual(max(values),0.)

    def test_one_leg_stride_on_either_side_and_stop(self):
        # Profile view of a raised knee. The ankle rises while the knee bends;
        # the other leg cannot provide a bilateral observation.
        for side in (0, 6):
            gait = Gait(self.cal)
            values, cues = [], set()
            for i in range(300):
                t = i/60
                angle = .95 * (1-math.cos(2*math.pi*t)) / 2 if t < 4 else 0.
                points = np.asarray(pose(t, math.pi/2))
                points[6-side:12-side, 2] = 0.
                joints = points[side:side+6]
                hip = joints[0, :2]
                joints[1, :2] = hip + [60*math.sin(angle), 60*math.cos(angle)]
                joints[2, :2] = joints[1, :2] + [-60*math.sin(angle/3), 60*math.cos(angle/3)]
                self.assertIsNone(observation(points, .35, allow_partial=True))
                values.append(gait.update_from_pose(t, None, points, .35))
                if gait.profile_cue:
                    cues.add(gait.profile_cue)
            self.assertEqual(max(values[:60]), 0.)  # One lift cannot start locomotion.
            self.assertGreater(np.mean(values[100:230]), .30)
            self.assertEqual(cues, {"left_leg_lift" if side == 0 else "right_leg_lift"})
            self.assertEqual(max(values[275:]), 0.)
            self.assertEqual(gait.update_from_pose(5., None, None, .35), 0.)
            self.assertIsNone(gait.leg_strides[side//6].interval)

    def test_visible_knee_motion_with_planted_ankle_stays_neutral(self):
        gait = Gait(self.cal)
        for i in range(360):
            t = i/60
            points = np.asarray(pose(t, math.pi*math.sin(t)))
            points[6:, 2] = 0.
            points[1, 0] += 34*math.sin(2*math.pi*t)
            points[2, 1] = 292.
            self.assertEqual(gait.update_from_pose(t, None, points, .35), 0.)

    def test_label_swaps_between_two_planted_legs_do_not_count_as_lifts(self):
        gait = Gait(self.cal)
        points = np.asarray(pose(0, math.pi/2))
        points[1, 0] += 29.
        points[2, 1] -= 12.
        for i in range(300):
            current = np.roll(points, 6 if i//30 % 2 else 0, axis=0)
            sample = observation(current, .35, allow_partial=True)
            self.assertEqual(gait.update_from_pose(i/60, sample, current, .35), 0.)

    def test_alternating_side_steps_and_planted_turns(self):
        from locomotion.gait import AlternatingFeet
        for moving in ("alternating", "one_foot", "together", "turn"):
            feet = AlternatingFeet()
            reported = []
            for i in range(360):
                t = i/60
                points = np.asarray(pose(t, math.sin(3*t) if moving == "turn" else 0.))
                if t < 4.5 and moving != "turn":
                    half = int(2*t)
                    step = 14*math.sin(math.pi*(2*t-half))**2
                    indices = {"alternating": [2 if half % 2 == 0 else 8],
                               "one_foot": [2], "together": [2,8]}[moving]
                    points[indices, 0] += step
                reported.append(feet.update(t, points, .35, self.cal.length, .70, False))
            if moving == "alternating":
                self.assertTrue(all(v is None for v in reported[:60]))
                measured = [v for v in reported[100:260] if v is not None]
                self.assertGreater(len(measured), 120)
                self.assertAlmostEqual(np.median(measured), .5, delta=.04)
                self.assertTrue(all(v is None for v in reported[305:]))
            else:
                self.assertTrue(all(v is None for v in reported), moving)

    def test_active_speed_handover_and_immediate_tracking_loss(self):
        from unittest.mock import patch
        gait = Gait(self.cal)
        points = np.asarray(pose(0, math.pi/2))
        sample = observation(points, .35, allow_partial=True)
        with patch.object(gait, "update", return_value=0.), patch.object(gait.feet, "update", return_value=.24):
            for i in range(20):
                points = np.asarray(pose(i/60, math.pi/2, 1.2))
                gait.update_from_pose(i/60, observation(points, .35), points, .35)
        before = gait.output_value
        self.assertEqual(gait.output_source, "alternating_feet")
        self.assertGreater(before, .75)
        gait.goal, gait.cue = .34, "stride_reversals"
        with patch.object(gait, "update", return_value=.34):
            after = gait.update_from_pose(20/60, sample, points, .35)
            self.assertLess(after, before)
            self.assertLessEqual(before-after, .06)
            for i in range(21,33):
                value = gait.update_from_pose(i/60, sample, points, .35)
            self.assertAlmostEqual(value, .34)
        self.assertEqual(gait.update_from_pose(33/60, None, None, .35), 0.)
        self.assertEqual(gait.output_value, 0.)

    def test_short_partner_dropout_requires_a_recent_visible_lift(self):
        for lift_age in (.05, .40):
            gait = Gait(self.cal)
            points = np.asarray(pose(0, math.pi/2))
            sample = observation(points, .35, allow_partial=True)
            gait.update_from_pose(1., sample, points, .35)
            gait.value = gait.goal = .65
            gait.leg_strides[0].last_lift = 1.-lift_age
            points[6:, 2] = 0.
            value = gait.update_from_pose(1.03, None, points, .35)
            self.assertEqual(value, .65 if lift_age < .15 else 0.)
            self.assertEqual(gait.update_from_pose(1.12, None, points, .35), 0.)
            points[:, 2] = 0.
            self.assertEqual(gait.update_from_pose(1.14, None, points, .35), 0.)

    def test_upper_body_sway_with_planted_shoes_sends_zero(self):
        # Swinging arms changes the estimated shoulder, hip and knee positions.
        # The far hip also blinks out in the side view; both shoes stay anchored.
        for yaw in (0., math.pi/2):
            gait = Gait(self.cal)
            moving_candidates = 0
            for i in range(420):
                t = i/60
                points = np.asarray(pose(t, yaw))
                for s, sign in ((0, 1), (6, -1)):
                    swing = math.sin(2*math.pi*t)*sign
                    points[s+5, 0] += 24*swing
                    points[s, 0] += 11*swing
                    points[s+1, 0] -= 19*swing
                    # A single noisy ankle should not overrule a stationary toe and heel.
                    points[s+2, 1] += 7*swing
                if yaw and i % 40 < 18:
                    points[6, 2] = .1
                sample = observation(points, .35, allow_partial=True)
                self.assertEqual(gait.update_from_pose(t, sample, points, .35), 0.)
                moving_candidates += gait.goal > .05
            self.assertGreater(moving_candidates, 30)
            self.assertTrue(gait.contact.planted)

    def test_march_resumes_after_planted_arm_swing(self):
        gait = Gait(self.cal)
        values = []
        for i in range(480):
            t = i/60
            points = np.asarray(pose(t, math.pi/2, 1.2 if 2.5 <= t < 5.5 else 0.))
            points[[0, 5, 6, 11], 0] += 9.*math.sin(2.*math.pi*t)
            sample = observation(points, .35, allow_partial=True)
            values.append(gait.update_from_pose(t, sample, points, .35))
        self.assertEqual(max(values[30:140]), 0.)
        self.assertGreater(np.mean(values[225:300]), .35)
        self.assertEqual(max(values[395:]), 0.)

    def test_visible_first_lift_starts_promptly_and_planted_shoes_stop(self):
        for fps in (24, 30, 60):
            for side in (-1, 1):
                with self.subTest(fps=fps, side=side):
                    gait = Gait(self.cal)
                    first = None
                    last_movement = None
                    for frame in range(7*fps):
                        t = frame/fps
                        # Four seconds of marching between two grounded poses.
                        elapsed = min(4., max(0., t-2.))
                        points = pose(side*elapsed, 0., 1.25)
                        sample = observation(points, .35, allow_partial=True)
                        axis = gait.update_from_pose(t, sample, points, .35)
                        if axis > .05:
                            if first is None:
                                first = t
                                self.assertEqual(gait.output_source, "first_step")
                                self.assertLessEqual(axis, .25*gait.cap)
                            last_movement = t
                        if 3. <= t < 5.9:
                            self.assertGreater(axis, .2)
                        if t > 6.45:
                            self.assertEqual(axis, 0.)
                    self.assertIsNotNone(first)
                    self.assertTrue(2. < first <= 2.25)
                    self.assertTrue(6. <= last_movement < 6.45)

    def test_lost_tracking_cancels_a_provisional_first_step(self):
        gait = Gait(self.cal)
        for frame in range(90):
            t = frame/30
            points = pose(max(0., t-2.), 0., 1.25)
            sample = observation(points, .35, allow_partial=True)
            if gait.update_from_pose(t, sample, points, .35) > .05:
                break
        self.assertEqual(gait.output_source, "first_step")
        self.assertEqual(gait.update_from_pose(t+.033, None, None, .35), 0.)
        for frame in range(2, 32):
            self.assertEqual(gait.update_from_pose(t+frame/30, sample, points, .35), 0.)

    def test_small_steps_need_alternating_knees_and_moving_shoes_to_ease_braking(self):
        from locomotion.gait import FootContact
        for fps in (24, 30, 60):
            for motion in ("stride", "knees_together", "shoes_still", "knee_hidden", "starting"):
                with self.subTest(fps=fps, motion=motion):
                    contact = FootContact()
                    for frame in range(2*fps):
                        t = frame/fps
                        points = np.asarray(pose(0., 0.))
                        # A clear step, then a much smaller shoe displacement
                        # with the knees passing each other, then a full stop.
                        transfer = min(.58, max(0., t-.5))
                        points[2:5, 0] += 55.*min(t, .5)
                        if motion != "shoes_still":
                            points[2:5, 0] += 6.4*transfer
                        points[1, 0] += 23.*transfer
                        points[7, 0] += (23. if motion == "knees_together" else -23.)*transfer
                        if motion == "knee_hidden" and t > .53:
                            points[7, 2] = 0.
                        contact.update(t, points, .35, 123., False, walking=motion != "starting")
                        if .94 <= t < 1.08:
                            self.assertEqual(contact.braking, 1. if motion == "stride" else 0.)
                        if t > 1.55:
                            self.assertEqual(contact.braking, 0.)

    def test_hiding_one_still_shoe_does_not_release_the_brake(self):
        from locomotion.gait import FootContact
        contact = FootContact()
        for frame in range(90):
            t = frame/60
            points = np.asarray(pose(0., 0.))
            if frame >= 60:
                points[8:11, 2] = 0.
            contact.update(t, points, .35, self.cal.length, False)
            if frame >= 50:
                self.assertEqual(contact.braking, 0.)
        for frame in range(90, 115):
            points[2:5, 1] -= 1.
            contact.update(frame/60, points, .35, self.cal.length, False)
        self.assertEqual(contact.braking, 1.)

    def test_two_slow_opposing_shoe_steps_restart_the_live_axis(self):
        # Move all three markers on one shoe over 160 ms, then the opposite shoe
        # 1.38 s later. The arms and torso are stationary throughout.
        for first in (0, 6):
            gait = Gait(self.cal)
            first_output = None
            witnessed_pair = False
            for i in range(260):
                t = i/60
                points = np.asarray(pose(0, .2))
                for side, onset in ((first, 1.5), (6-first, 2.88)):
                    amount = np.clip((t-onset)/.16, 0., 1.)
                    points[side+2:side+5, 0] += 19.*amount
                sample = observation(points, .35, allow_partial=True)
                value = gait.update_from_pose(t, sample, points, .35)
                if value > .05 and first_output is None:
                    first_output = t
                witnessed_pair |= gait.output_source == "shoe_step_pair"
            self.assertTrue(witnessed_pair)
            self.assertIsNotNone(first_output)
            self.assertGreater(first_output, 2.88)
            self.assertLess(first_output, 3.15)
            self.assertEqual(gait.output_value, 0.)

    def test_shoe_pair_rejects_taps_common_motion_and_occlusion(self):
        from locomotion.gait import ShoeStepPair
        for mode in ("one_shoe", "both_together", "occluded", "too_late"):
            steps = ShoeStepPair()
            for i in range(240):
                t = i/60
                left = 12. if .4 <= t < .6 else 0.
                right = 12. if 1.6 <= t < 1.8 else 0.
                if mode == "one_shoe":
                    travel = (left+right, 0.)
                elif mode == "both_together":
                    travel = (left+right, left+right)
                elif mode == "occluded" and .8 < t < 1.3:
                    travel = (left, None)
                elif mode == "too_late":
                    travel = (left, 12. if 3. < t < 3.3 else 0.)
                else:
                    travel = (left, right)
                self.assertFalse(steps.update(t, travel, 125., .67), mode)

    def test_quiet_shoes_stop_early_and_stay_planted_through_jitter(self):
        from locomotion.gait import FootContact
        contact = FootContact()
        last_moving = first_stop = None
        for i in range(270):
            t = i/60
            points = np.asarray(pose(0, .2))
            if t < 2.:
                points[2:5, 0] += 9.*math.sin(2*math.pi*t)
            if t > 3.:
                points[8, 0] += 8.*math.sin(4*math.pi*t)
            planted = contact.update(t, points, .35, self.cal.length, False)
            if contact.last_motion is not None:
                last_moving = contact.last_motion
            if t > 2.1 and planted and first_stop is None:
                first_stop = t
                self.assertLess(first_stop-last_moving, .52)
            if t >= 3.:
                self.assertTrue(planted)
        self.assertIsNotNone(first_stop)

    def test_hidden_hip_needs_prior_lock_and_two_legs(self):
        fr = PlayerFraming([.1,.1,.8,.8])
        points = np.asarray(pose(0,1.57))
        points[0,2] = 0
        sample = observation(points,.35,allow_partial=True)
        self.assertIsNotNone(sample)
        for i in range(50):
            self.assertFalse(fr.advance(i/60,points,(400,800),.35,sample))
        points[1:5,2] = 0
        self.assertIsNone(observation(points,.35,allow_partial=True))
        points = np.asarray(pose(0,1.57))
        points[[0,6],2] = 0
        self.assertIsNone(observation(points,.35,allow_partial=True))

    def test_cropped_leg_keeps_box_on_player_with_neutral_output(self):
        fr = PlayerFraming([.15,.05,.55,.88])
        shape = (400,800)
        for i in range(160):
            points = np.array(pose(i/60,1.6,center=350+i*1.8))
            if i>30:
                points[6:,2] = 0.
            sample = observation(points,.35,allow_partial=True)
            ok = fr.advance(i/60,points,shape,.35,sample)
            if i>30:
                self.assertFalse(ok)
                self.assertTrue(fr.tracking)
        x,_,w,_=fr.box
        self.assertAlmostEqual(x+w/2, (350+159*1.8)/800,delta=.055)
        for i in range(160,200):
            fr.advance(i/60,None,shape,.35,None)
        self.assertFalse(fr.tracking)
