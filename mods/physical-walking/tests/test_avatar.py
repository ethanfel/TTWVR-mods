import http.client
import json
import time
import unittest
from unittest.mock import patch

from locomotion.avatar import AvatarSource, bone_pose, stride_state, ROUTES


def person():
    # Front-facing test pose in unmirrored sensor coordinates.
    return [[180,240,1],[180,312,1],[180,382,1],[180,389,1],[180,383,1],[182,150,1],
            [140,240,1],[140,312,1],[140,382,1],[140,389,1],[140,383,1],[138,150,1],
            [191,194,1],[192,230,1],[130,191,1],[130,229,1],[160,125,1],[165,115,1],[155,115,1]]


class AvatarTests(unittest.TestCase):
    def test_fixed_schema_and_front_facing_turn(self):
        points=person()
        rest=bone_pose(points,.35)
        self.assertEqual(set(rest), {"tracked","torso","head","limbs"})
        self.assertEqual(len(rest["limbs"]),8)
        points[13][1]=120
        self.assertGreater(bone_pose(points,.35)["limbs"][1][1],.5)
        points[16][0]=500
        turned=bone_pose(points,.35)
        self.assertLess(abs(turned["torso"][0])+abs(turned["head"][0]),.5)
        points[13][2]=0
        self.assertIsNone(bone_pose(points,.35)["limbs"][1])
        points[5][2]=0
        self.assertIsNotNone(bone_pose(points,.35))
        points[11][2]=0
        self.assertIsNone(bone_pose(points,.35))

    def test_profile_with_level_torso_does_not_lean_or_cross(self):
        points=person()
        points[5][:2]=[161,174]
        points[11][:2]=[160,146]
        points[0][:2]=[161,264]
        points[6][:2]=[160,236]
        points[12][:2]=[111,197]
        pose=bone_pose(points,.35)
        self.assertAlmostEqual(pose["torso"][1],0.)
        self.assertLess(abs(pose["limbs"][0][0]),.05)

    def test_stride_uses_recent_cadence_and_expires_swing_hint(self):
        from types import SimpleNamespace as NS
        gait=NS(c=NS(normal_interval=.6), cap=.85, previous_interval=.45, last_edge=9.9,
                feet=NS(interval=.35,last_edge=9.7), shoe_steps=NS(last_side=0,last_step=9.9))
        self.assertEqual(stride_state(gait,10,.85),[1.,.45,0,.1])
        self.assertEqual(stride_state(gait,12,0),[0.,.6,-1,0.])

    def test_source_has_no_camera_route_and_expires_to_idle(self):
        # The private game model is optional in a source checkout.
        from pathlib import Path
        with patch.dict(ROUTES,{"/wanderer.json":(Path(__file__),"application/json"),
                                "/three.module.min.js":(Path(__file__),"text/javascript"),
                                "/three.core.min.js":(Path(__file__),"text/javascript")}):
            server=AvatarSource(0)
            self.addCleanup(server.close)
            conn=http.client.HTTPConnection("127.0.0.1",server.http.server_port)
            self.addCleanup(conn.close)
            def get(path, headers=None):
                conn.request("GET",path,headers=headers or {})
                reply=conn.getresponse()
                return reply, reply.read()
            server.update(person(),.35)
            reply,data=get("/pose")
            self.assertTrue(json.loads(data)["tracked"])
            self.assertIn("camera=()",reply.getheader("Permissions-Policy"))
            self.assertEqual(get("/camera")[0].status,404)
            self.assertEqual(get("/../settings.toml")[0].status,404)
            self.assertEqual(get("/pose",{"Host":"invalid.example"})[0].status,403)
            with patch("locomotion.avatar.time.monotonic",return_value=time.monotonic()+1):
                self.assertEqual(json.loads(get("/pose")[1]),{"tracked":False})
            server.pause()
            self.assertEqual(json.loads(get("/pose")[1]), {"tracked":False,"sleeping":True})
            server.update(person(),.35)
            self.assertTrue(json.loads(get("/pose")[1])["tracked"])
