"""Pointer controls on the displayed image, using HighGUI client coordinates."""
import cv2
import numpy as np


class TrackerControls:
    height = 76

    def __init__(self):
        self.buttons = []
        self.pressed = None
        self.pointer = (-1, -1)
        self.pending = None

    def action_at(self, x, y):
        for left, right, action in self.buttons:
            if left <= x < right and 8 <= y < self.height-8:
                return action
        return None

    def mouse(self, event, x, y, flags, param):
        self.pointer = (x, y)
        action = self.action_at(x, y)
        if event == cv2.EVENT_LBUTTONDOWN:
            self.pressed = action
        elif event == cv2.EVENT_LBUTTONUP:
            if action is not None and action == self.pressed:
                self.pending = action
            self.pressed = None

    def take(self):
        action, self.pending = self.pending, None
        return action

    def poll(self, window, delay=1):
        key = cv2.waitKey(delay) & 255
        # On Win32 the X destroys the HWND during waitKey. imshow would recreate it.
        try:
            visible = cv2.getWindowProperty(window, cv2.WND_PROP_VISIBLE)
        except cv2.error:
            visible = -1
        if visible < 1 or key in (27, ord("q"), ord("Q")):
            return key, "quit"
        return key, self.take()

    def wait_for_resume(self, window, message, *, rack=False):
        panel = np.zeros((136, 520, 3), dtype=np.uint8)
        self.pressed = self.pending = None
        self.draw(panel, calibrating=False, calibrated=False, armed=False, sleeping=True, rack=rack)
        cv2.putText(panel, message, (12, 112), cv2.FONT_HERSHEY_SIMPLEX, .65, (245,245,245), 1, cv2.LINE_AA)
        cv2.imshow(window, panel)
        while True:
            key, action = self.poll(window, 100)
            if action == "quit":
                return False
            if action in ("resume", "rack"):
                return action
            if key in (32, ord("p"), ord("P")):
                return "resume"

    def draw(self, canvas, *, calibrating, calibrated, armed, starting=False, rack=False, top_bar=False, rear_post=False, sleeping=False):
        width = canvas.shape[1]
        quit_width = 68
        action_count = 2 + int(rack) + int(top_bar) + int(rear_post)
        button_width = min(240 if rack else 260, (width-16-8*action_count-quit_width)//action_count)
        widths = [button_width]*action_count + [quit_width]
        actions = [None if calibrating or starting else "calibrate",
                   ("disarm" if armed else "arm") if calibrated and not calibrating else None,
                   "quit"]
        labels = ["Calibrating..." if calibrating else "Start calibration",
                  "Disarm walking" if armed else "Arm walking", "Quit"]
        if rack:
            actions.insert(2, None if calibrating or starting or armed else "rack")
            labels.insert(2, "Align rack")
        if top_bar:
            actions.insert(-1, None if calibrating or starting or armed else "top_bar")
            labels.insert(-1, "Mark top bar")
        if rear_post:
            actions.insert(-1, None if calibrating or starting or armed else "rear_post")
            labels.insert(-1, "Mark rear post")
        if sleeping:
            actions, labels = ["resume", "quit"], ["Resume tracking", "Quit"]
            if rack:
                actions.insert(1, "rack")
                labels.insert(1, "Align rack")
            count = len(actions)-1
            widths = [min(260, (width-16-quit_width-8*count)//count)]*count + [quit_width]
        x = (width-sum(widths)-8*(len(widths)-1))//2
        self.buttons = []
        for size, action in zip(widths, actions):
            self.buttons.append((x, x+size, action))
            x += size+8

        canvas[:self.height] = (30, 28, 25)
        hovered = self.action_at(*self.pointer)
        for (x, right, action), label in zip(self.buttons, labels):
            top, bottom = 8, self.height-8
            fill = (114, 85, 39) if action == "calibrate" else (72, 103, 44)
            if action in ("disarm", "quit"):
                fill = (44, 65, 145)
            if action is None:
                fill = (57, 54, 51)
            cv2.rectangle(canvas, (x, top), (right-1, bottom-1), fill, cv2.FILLED)
            if action is not None and action == hovered:
                cv2.rectangle(canvas, (x, top), (right-1, bottom-1), (235, 230, 215), 2)
            scale = min(.82, (right-x-16)/cv2.getTextSize(label, cv2.FONT_HERSHEY_SIMPLEX, 1., 2)[0][0])
            (tw, th), _ = cv2.getTextSize(label, cv2.FONT_HERSHEY_SIMPLEX, scale, 2)
            origin = (x+(right-x-tw)//2, (top+bottom+th)//2)
            color = (252, 250, 248) if action else (166, 163, 160)
            cv2.putText(canvas, label, origin, cv2.FONT_HERSHEY_SIMPLEX, scale, color, 2, cv2.LINE_AA)
