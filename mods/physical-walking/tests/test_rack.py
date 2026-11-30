import unittest
from unittest.mock import patch
import cv2
import numpy as np
from locomotion.rack import ACK, PACKET, AUTO_PACKET, STATUS, Alignment, FLOOR, RackMap, RackWatch, RackRetry, hands_up_to_retry, make_map


class RackTests(unittest.TestCase):
    def setUp(self):
        self.img = np.random.default_rng(42).integers(0,255,(480,640,3),np.uint8)
        self.corners = np.float32([[130,420],[550,380],[430,190],[220,210]])
        self.floor = RackMap(make_map(self.img,self.corners,270))
        self.to_image = cv2.getPerspectiveTransform(FLOOR,self.corners)
        self.points = np.ones((12,3))
        feet = np.float32([[-.03,.14],[-.03,.26],[.22,.14],[.22,.26]])
        self.points[[3,4,9,10],:2] = cv2.perspectiveTransform(feet[:,None,:],self.to_image)[:,0]

    def test_projective_stance_and_moved_camera(self):
        np.testing.assert_allclose(self.floor.stance(self.points,.35).mean(0),[.095,.20],atol=1e-5)
        self.assertTrue(self.floor.matches(self.img,270))
        self.assertFalse(self.floor.matches(self.img,0))
        self.assertFalse(self.floor.matches(np.roll(self.img,35,axis=1),270))
        self.points[4,2]=0
        self.assertIsNone(self.floor.stance(self.points,.35))

    def test_alignment_requires_stability_and_game_ack(self):
        with patch("locomotion.rack.socket.socket") as factory:
            sock=factory.return_value
            sock.recv.side_effect=BlockingIOError
            alignment=Alignment(self.floor,0.)
            for t in np.arange(0,5.73,.05):
                done,_=alignment.update(t,t,self.img,270,self.points,.35)
                self.assertFalse(done)
            sock.send.assert_not_called()
            done,_=alignment.update(5.8,5.8,self.img,270,self.points,.35)
            self.assertFalse(done)
            tag,nonce,_,x,z=PACKET.unpack(sock.send.call_args.args[0])
            self.assertEqual(tag,b"RKA1")
            np.testing.assert_allclose([x,z],[.095,.20],atol=1e-5)
            sock.recv.side_effect=None
            sock.recv.return_value=ACK.pack(b"RKO1",nonce)
            self.assertTrue(alignment.update(5.85,5.85,self.img,270,self.points,.35)[0])
            alignment.close()

    def test_watch_requires_fresh_game_reply(self):
        with patch("locomotion.rack.socket.socket") as factory:
            sock = factory.return_value
            sock.recv.side_effect = ConnectionResetError
            watch = RackWatch()
            self.assertIsNone(watch.poll(0))
            tag, cookie = ACK.unpack(sock.send.call_args.args[0])
            self.assertEqual(tag, b"RKQ2")
            sock.recv.side_effect = None
            sock.recv.return_value = STATUS.pack(b"RKN2", cookie ^ 1, 123)
            self.assertIsNone(watch.poll(.05))
            sock.recv.return_value = STATUS.pack(b"RKN2", cookie, 123)
            self.assertEqual(watch.poll(.1), 123)
            self.assertIsNone(watch.poll(3))
            watch.close()

    def test_hands_free_alignment_requires_forward_stance_and_room_generation(self):
        sideways = self.points.copy()
        shoes = np.float32([[-.10, .22],[-.22, .22],[.12, .23],[.00, .23]])
        sideways[[3,4,9,10],:2] = cv2.perspectiveTransform(shoes[:,None,:],self.to_image)[:,0]
        self.assertIsNone(self.floor.stance(sideways,.35,require_forward=True))
        with patch("locomotion.rack.socket.socket") as factory:
            sock = factory.return_value
            sock.recv.side_effect = BlockingIOError
            alignment = Alignment(self.floor, 0., generation=731)
            self.assertFalse(alignment.update(7.,7.,self.img,270,None,.35)[0])
            for t in np.arange(7.1,9.,.05):
                alignment.update(t,t,self.img,270,sideways,.35)
            sock.send.assert_not_called()
            for t in np.arange(9.,10.,.05):
                alignment.update(t,t,self.img,270,self.points,.35)
            tag, nonce, _, x, z, generation = AUTO_PACKET.unpack(sock.send.call_args.args[0])
            self.assertEqual((tag,generation),(b"RKB2",731))
            np.testing.assert_allclose([x,z],[.095,.20],atol=1e-5)
            self.assertFalse(alignment.confirmed)
            sock.recv.side_effect = None
            sock.recv.return_value = ACK.pack(b"RKO1",nonce)
            self.assertTrue(alignment.update(10.,10.,self.img,270,self.points,.35)[0])
            self.assertTrue(alignment.confirmed)
            alignment.close()

    def test_registers_shift_and_requires_recent_fit_for_occlusion(self):
        shift = np.float32([[1,0,6],[0,1,4]])
        moved = cv2.warpAffine(self.img,shift,(640,480))
        obscured = moved.copy()
        for x,y in self.corners[:2].astype(int):
            obscured[y-40:y+40,x-40:x+40] = 0
        with patch("locomotion.rack.time.monotonic",side_effect=[1.,2.,2.5,6.]):
            self.assertFalse(self.floor.matches(obscured,270))
            self.assertTrue(self.floor.matches(moved,270))
            pts=self.points.copy()
            pts[:,0]+=6
            pts[:,1]+=4
            np.testing.assert_allclose(self.floor.stance(pts,.35).mean(0), [.095,.20],atol=.012)
            self.assertTrue(self.floor.matches(obscured,270))
            self.assertFalse(self.floor.matches(obscured,270))

    def test_timeout_and_deliberate_retry(self):
        with patch("locomotion.rack.room_socket") as sock:
            sock.return_value.recv.side_effect=BlockingIOError
            a=Alignment(self.floor,0.,generation=37)
            self.assertFalse(a.update(10.,10.,self.img,270,None,.35)[0])
            self.assertEqual(a.reason,"feet")
            done,reason=a.update(20.,20.,self.img,270,None,.35)
            self.assertTrue(done)
            self.assertIn("both shoes",reason)
            sock.return_value.send.assert_not_called()
        retry=RackRetry()
        for t in (0.,.1,.8):
            self.assertFalse(retry.update(t,True))
        self.assertFalse(retry.update(1.,False))
        self.assertFalse(retry.update(1.1,True))
        self.assertFalse(retry.update(1.2,None))
        for t in np.arange(1.3,1.94,.05):
            self.assertFalse(retry.update(t,True))
        self.assertTrue(retry.update(2.,True))
        points=np.ones((12,3))
        points[[0,6],1]=150
        points[[5,11],1]=100
        arms=np.float32([[0,95,1],[0,60,1],[10,95,1],[10,65,1]])
        self.assertTrue(hands_up_to_retry(points,arms,.35))
        arms[1,2]=0
        self.assertIsNone(hands_up_to_retry(points,arms,.35))

    def test_hand_corner_mode_suppresses_webcam_and_targets_reset_to_current_room(self):
        with patch("locomotion.rack.room_socket") as factory:
            sock=factory.return_value
            sock.recv.side_effect=BlockingIOError
            watch=RackWatch()
            watch.poll(0.)
            cookie=ACK.unpack(sock.send.call_args.args[0])[1]
            sock.recv.side_effect=None
            for tag,state in ((b"RKHW","tracking"),(b"RKHP","place"),(b"RKBP","back"),(b"RKFP","front"),(b"RKQP","quick"),(b"RKFE","front_retry"),(b"RKTP","top_bar"),(b"RKTD","bar_done"),(b"RKTU","bar_unsaved"),(b"RKPP","rear_post"),(b"RKPU","rear_unsaved"),(b"RKPD","parts_done"),(b"RKPO","rear_done"),(b"RKHD","done")):
                sock.recv.return_value=STATUS.pack(tag,cookie,37)
                self.assertIsNone(watch.poll(.1))
                self.assertEqual(watch.corner_state,state)
            watch.request_corner(.2)
            tag,_,generation=STATUS.unpack(sock.send.call_args.args[0])
            self.assertEqual((tag,generation),(b"RKHR",37))
            watch.request_corner(.2,part="top_bar")
            tag,_,generation=STATUS.unpack(sock.send.call_args.args[0])
            self.assertEqual((tag,generation),(b"RKTR",37))
            watch.request_corner(.2,part="rear_post")
            tag,_,generation=STATUS.unpack(sock.send.call_args.args[0])
            self.assertEqual((tag,generation),(b"RKRR",37))
            sock.recv.return_value=STATUS.pack(b"RKN2",cookie,42)
            self.assertEqual(watch.poll(.3),42)
            self.assertIsNone(watch.corner_state)
