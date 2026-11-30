import math
import unittest
import wave
import numpy as np

from locomotion.camera import initial_player_box, upright_frame

from locomotion.gait import Calibration, observation
from locomotion.guidance import AUDIO_DIR, GuidedCalibration, VisibilityTimeout
from locomotion.pose import PlayerFraming, visibility_issue


class CalibrationGuideTests(unittest.TestCase):
    def test_wait_cues_sampling_and_stop(self):
        cues = []
        guide = GuidedCalibration(0., cues.append)
        for frame in range(1200):
            t = frame/30
            finished = guide.update(t, t)
            if t < 10:
                self.assertEqual(cues, [])
            if finished:
                break
        self.assertAlmostEqual(t, 37.5)
        for index, (start, end) in enumerate(((12.5,16.5), (19.,27.), (29.5,37.5))):
            stamps = [stamp for stamp, _ in guide.phases[index]]
            self.assertAlmostEqual(stamps[0], start)
            self.assertAlmostEqual(stamps[-1], end)
        self.assertTrue(guide.update(80, None))
        self.assertEqual(cues, ["still", "slow", "normal"])

    def test_reacquires_only_interrupted_stage(self):
        cues = []
        guide = GuidedCalibration(0., cues.append)
        for frame in range(1700):
            t = frame/30
            hidden = t < 11. or 22. <= t < 24.
            if guide.update(t, None if hidden else t, "feet"):
                break
        self.assertEqual(cues, ["feet","still","slow","feet","slow","normal"])
        self.assertLess(guide.phases[1][0][0], 22.)
        self.assertGreater(guide.phases[1][-1][0], 24.)
        self.assertEqual(guide.stage, 3)

    def test_intermittent_detection_and_short_gaps_can_finish(self):
        cues=[]
        guide=GuidedCalibration(0., cues.append)
        for frame in range(1500):
            t=frame/30
            hidden = frame % 6 == 0 or 23 < t < 23.75
            if guide.update(t,None if hidden else t):
                break
        self.assertEqual(guide.stage, 3)
        self.assertEqual([cue for cue in cues if cue in ("still","slow","normal")], ["still","slow","normal"])
        self.assertTrue(guide.phases[1][0][0] < 23 < guide.phases[1][-1][0])

    def test_never_walks_blind_and_times_out(self):
        cues = []
        guide = GuidedCalibration(0., cues.append)
        for frame in range(1050):
            self.assertFalse(guide.update(frame/30, None, "body"))
        with self.assertRaises(VisibilityTimeout):
            guide.update(35., None)
        self.assertEqual(cues, ["body"])
        self.assertEqual(guide.phases, [[],[],[]])

    def test_framing_follows_player_and_recovers_after_leaving_crop(self):
        framing = PlayerFraming([.25, .25, .45, .7])
        shape = (1000, 800)
        def frame(t, center):
            x, y, w, h = framing.box
            points = []
            for side in (-1, 1):
                for offset in (0., .12, .22, .22, .22, -.19):
                    px, py = center+side*.034, .54+offset
                    confidence = float(x <= px < x+w and y <= py < y+h)
                    points.append((800*px,1000*py,confidence))
            sample = observation(points, .35)
            return framing.advance(t, points, shape, .35, sample)
        for i in range(120):
            center = .43+i*.0028
            acquired = frame(i/60, center)
            if i >= 6:
                self.assertTrue(acquired)
        x,y,w,h = framing.box
        self.assertAlmostEqual(x+w/2, center, delta=.05)
        self.assertLess(w, .62)
        last_good = framing.box.copy()
        for i in range(120, 130):
            self.assertFalse(frame(i/60, -1))
            self.assertEqual(framing.box, last_good)
        seen_full = False
        for i in range(130, 220):
            seen_full |= framing.box == [0., 0., 1., 1.]
            acquired = frame(i/60, .14)
        self.assertTrue(seen_full)
        self.assertTrue(acquired)
        self.assertLess(framing.box[0], .11)
        for d in range(2):
            self.assertGreaterEqual(framing.box[d], 0.)
            self.assertLessEqual(framing.box[d]+framing.box[d+2], 1.000001)

    def test_visibility_names_missing_foot(self):
        points = [[0, 0, .8] for _ in range(12)]
        points[8][2] = points[9][2] = .1
        self.assertEqual(visibility_issue(points,.35,False), ("feet", "Missing: right foot"))

    def test_guided_stationary_march_fits_both_paces(self):
        guide = GuidedCalibration(0., lambda cue: None)
        for frame in range(1200):
            t = frame/30
            hz = 0. if t < 16.5 else .7 if t < 27. else 1.15
            pose = []
            for side in (-1, 1):
                x = 200 + side*17
                lift = 20 * max(0., side*math.sin(t*2*math.pi*hz))
                pose.extend(((x,120,1), (x,180-lift*.8,1), (x,245-lift,1),
                             (x+5,246-lift,1), (x-4,244-lift,1), (x,60,1)))
            if guide.update(t, observation(pose, .35)):
                break
        cal = Calibration.fit(guide.phases)
        self.assertAlmostEqual(cal.slow_interval, .5/.7, delta=.04)
        self.assertAlmostEqual(cal.normal_interval, .5/1.15, delta=.04)

    def test_portrait_uses_full_sensor_and_wider_player_box(self):
        sensor=np.arange(5*8).reshape(5,8).astype(np.uint8)
        self.assertIs(upright_frame(sensor,0),sensor)
        portrait=upright_frame(sensor,90)
        self.assertEqual(portrait.shape,(8,5))
        self.assertEqual(portrait[0,-1],sensor[0,0])
        np.testing.assert_array_equal(upright_frame(portrait,270),sensor)
        config={"width":1280,"height":720,"roi":[.3,.03,.4,.94]}
        self.assertEqual(initial_player_box(config,0),config["roi"])
        self.assertEqual(initial_player_box(config,90),[0.,.03,1.,.94])

    def test_bundled_voice_clips(self):
        for cue in ("still", "slow", "normal", "done", "failed", "feet", "upper", "body", "delay", "failed_visibility"):
            with self.subTest(cue=cue), wave.open(str(AUDIO_DIR / f"{cue}.wav")) as clip:
                duration = clip.getnframes() / clip.getframerate()
                self.assertGreater(duration, .5)
                if cue in ("still", "slow", "normal"):
                    self.assertLess(duration, 2.5)
