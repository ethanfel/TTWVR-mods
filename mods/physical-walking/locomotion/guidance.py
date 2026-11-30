"""Offline voice prompts and timing for a single camera calibration."""
import os
from pathlib import Path
import shutil
import subprocess


AUDIO_DIR = Path(__file__).with_name("prompts")
STAGES = (
    ("still", "Stand still", 4.0),
    ("slow", "March slowly in place", 8.0),
    ("normal", "March in place at your normal pace", 8.0),
)


class PromptPlayer:
    def __init__(self):
        self.process = None
        self.player = None
        if os.name != "nt":
            self.player = next((path for name in ("pw-play", "paplay", "aplay")
                                if (path := shutil.which(name))), None)

    def check(self):
        if os.name != "nt" and not self.player:
            raise OSError("Voice prompts need pw-play, paplay, or aplay.")
        if self.process and self.process.poll() not in (None, 0):
            self.process = None
            raise OSError("Voice playback failed. Check the desktop audio output.")

    def play(self, cue):
        self.check()
        self.stop()
        clip = AUDIO_DIR / f"{cue}.wav"
        if os.name == "nt":
            import winsound
            winsound.PlaySound(str(clip), winsound.SND_FILENAME | winsound.SND_ASYNC | winsound.SND_NODEFAULT)
        else:
            self.process = subprocess.Popen([self.player, str(clip)])

    def stop(self):
        if os.name == "nt":
            import winsound
            winsound.PlaySound(None, 0)
        elif self.process:
            if self.process.poll() is None:
                self.process.terminate()
            self.process.wait()
            self.process = None


class VisibilityTimeout(ValueError):
    pass


class GuidedCalibration:
    """Time the exercises only after the camera has found the standing player."""
    def __init__(self, started, play):
        self.play = play
        self.stage = -1
        self.ready_at = started + 10.0
        self.expires = self.ready_at + 25.
        self.collect_from = self.ready_at
        self.measured = 0.
        self.visible_from = self.last_valid = None
        self.waiting = True
        self.hinted = False
        self.phases = [[] for _ in STAGES]
        self.note = "Get into position"

    def start_stage(self, index, t):
        new_stage = index != self.stage
        self.stage = index
        cue, _, duration = STAGES[index]
        self.play(cue)
        self.collect_from = t + 2.5
        if new_stage:
            self.expires = self.collect_from + duration + 25.
        if new_stage:
            self.measured = 0.
        self.waiting = self.hinted = False

    def update(self, t, sample, issue="body"):
        if self.stage == len(STAGES):
            return True
        gap = t-self.last_valid if self.last_valid is not None else float("inf")
        if sample is not None:
            if self.visible_from is None or gap > .20:
                self.visible_from = t
            self.last_valid = t
        elif gap > .20:
            self.visible_from = None
        if t < self.ready_at:
            self.note = f"Get into position  {self.ready_at-t:.1f}s"
            return False
        if t >= self.expires:
            name = STAGES[self.stage][1] if self.stage >= 0 else "Finding player"
            raise VisibilityTimeout(f"{name}: couldn't track both legs long enough ({self.measured:.1f}s captured).")
        if not self.waiting and gap > 1.25:
            # Keep good samples. The cadence fitter ignores intervals across gaps.
            self.waiting = True
            self.hinted = False
        if self.waiting:
            if sample is not None and self.visible_from is not None and t-self.visible_from >= .3:
                self.start_stage(max(0, self.stage), t)
            else:
                self.note = "Waiting for a clear view of both legs"
                if not self.hinted and sample is None:
                    self.play(issue)
                    self.hinted = True
            return False
        if t >= self.collect_from and sample is not None:
            self.phases[self.stage].append((t, sample))
            if 0 < gap <= .15:
                self.measured += min(gap, t-self.collect_from)
        _, label, duration = STAGES[self.stage]
        self.note = f"{label}  {max(0., duration-self.measured):.1f}s"
        if self.measured + 1e-6 >= duration:
            if self.stage+1 == len(STAGES):
                self.stage += 1
                return True
            self.start_stage(self.stage+1, t)
        return False
