# Webcam locomotion for Fallout TTWVR

## First playtest

Use one Elgato Facecam Neo on a tripod and an ordinary nonslip floor. Wear the Quest 3 and keep both controllers. The first game target is Fallout TTWVR on Windows, with Virtual Desktop using its native VDXR runtime. The camera app should also run on Linux. The eventual rack can be marked as a tracking area in the camera preview after the floor test. The outside dimensions in the product photo are not tracking or collision boundaries.

| What you do | Intended response |
| --- | --- |
| Enter the outlined area and face your usual play direction | Preview shows whether the hips, knees and both feet are visible. Calibrate standing still, slow alternating steps and a normal pace. Try a front-oblique view if the feet overlap. |
| Arm walking | A short countdown gives you time to stand comfortably. Standing still produces zero forward input. |
| Alternate your feet in place | Walk forward along TTWVR’s configured movement direction. A slow shuffle should work with the feet close to the floor. Increase speed smoothly toward the calibrated normal pace. |
| Physically turn around | The view follows the headset. The webcam keeps tracking through the turn and looks for alternating leg motion from the new angle. |
| Plant your feet | Stop after a short settling interval. A single adjustment of your stance should not restart walking. |
| Aim, reload, turn with the right stick, or draw from a holster | Quest controls continue to work. Reaching, bending to loot, squatting, or looking around with feet planted should produce zero forward input. |
| Use the physical movement stick | Strafe while walking in place, push forward to add speed, or pull back to retreat. Center the stick to return immediately to your current walking pace. |
| Open a menu, disarm, leave the area, or lose reliable tracking | Send zero. After reacquisition, wait for fresh steps. If the tracker crashes, the receiver must return to zero within 250 ms. Menu detection must be verified in TTWVR, including the wrist Pip-Boy. |

The first version generates a forward magnitude from 0 to 1. TTWVR keeps control of turning and movement direction. Sideways and backward travel are available through the physical stick. Calibrate in your usual stance. During play you can pivot through a full turn and resume marching at the new heading. The webcam detects steps and the headset supplies the physical turn.

## Physical walking modes

Choose the movement source in the Windows launcher. Physical starts in the DLL when a save is playable and the headset settles. Webcam and Combined also require arming the camera. Each mode uses the same forward axis, manual stick blending and TTWVR's configured movement direction.

| Mode | How it plays |
| --- | --- |
| Webcam | The existing camera tracker reads your legs. Keep using the saved calibration for the selected pose model. |
| Physical | March naturally to move with the stick centered. Headset motion alone supplies cadence and speed, from a slow walk to a brisk pace. Feet, hands, body tracking and a webcam are unnecessary for gait detection. |
| Combined | RTMW3D supplies the pace when the legs are clear. The headset can carry an established stride across a short uncertain camera interval. Confidently planted shoes stop movement. Low head motion on its own cannot veto a clear, gentle camera step. |

### Player controls

- Click **Use in Fallout** to save the mode. Arm camera movement in the tracker for Webcam or Combined. Physical runs entirely in the DLL. Menu entry, loading, tracking loss and a change of mode interrupt headset gait. On return, settle briefly and acquire a fresh rhythm.
- Look around, aim, draw and turn freely. Direction follows the game's current movement setting. Use the left stick to strafe, boost or reverse and the right stick to turn. Keep the existing stick-click sprint and Fallout's AP rules.
- Physical runs without opening a camera or loading an inference model. Combined uses the normal RTMW3D profile. Rack alignment and avatar capture have their own inputs. A headset alone supplies no leg or arm poses for OBS.

### Detecting a step

Use timestamped tracking-space headset height in metres. World-space player height would also contain elevators, stairs and game movement. Sample each valid headset update and discard discontinuities after a recenter, a tracking interruption or a long sample gap. Smooth vertical velocity and measure each rise and fall. Reject isolated dips and require a repeating rhythm before starting from rest. A larger or faster repeated step should increase pace smoothly. Decay promptly after the last measured motion. Physical-only tracking can confuse deliberate rhythmic bobbing with marching.

Combine independent observations into one bounded axis. Track camera freshness, measured shoe travel, planted feet and confirmed steps independently of a numerical speed of zero. In Combined, carry the last leg-supported pace for a short bounded time only while fresh headset motion supports the rhythm. Give planted feet and a confirmed stationary pivot priority. Resume camera control smoothly when both feet return. A lost player, a stalled camera process or expired movement packets stop Combined. Physical remains available as an explicit standalone choice.

### Validation

Record timestamps, headset height, tracking validity, camera pace and evidence, physical pace and the chosen output on the same time base. A playtest should cover gentle and brisk stepping, an abrupt stop, looking down, a single crouch and stand, drawing from each holster, rotating in place and continuing a march through a full turn. Also test menus, recentering, tracking loss and a camera disconnect. Compare all three outputs on the same recording. Measure start latency, time to neutral, extra movement during stationary actions and short gaps during sustained walking. The previous RTMW3D recordings have leg data but lack headset height.

## What to reuse

- The first SteamVR bridge candidate is SlimStep VR (MIT). Its driver registers a device with the treadmill role and writes normalized trackpad and joystick Y values. Substitute a local stream of forward speed for the serial load-cell input. Its current build targets Windows. The Linux camera application can be developed independently of a Linux driver port. [Driver source](https://github.com/Cycrus/slimstep_vr/tree/main/openvr_driver/openvr_treadmill_driver_src/src)
- CamVR (Apache-2.0) implements single-webcam tracking, headset-relative calibration and five SteamVR body trackers. Its calibration is relevant for later body-anchored holsters. It currently uses MediaPipe and documents Windows support. [CamVR](https://github.com/ProGaMEr110521/CameraFBT_VR)
- Sports2D (BSD-3-Clause) provides an existing Windows/Linux webcam and body-with-feet workflow for an independent comparison. RTMLib publishes ONNX model choices for both candidates below. [Sports2D](https://github.com/davidpagnon/Sports2D) · [RTMLib model zoo](https://github.com/Tau-J/rtmlib)
- OpenVR-WalkInPlace is an alternate binding reference. It documents binding its custom virtual controller to a hand. Before adopting this path, test coexistence with both Quest controllers. [Upstream binding guide](https://github.com/pottedmeat7/OpenVR-WalkInPlace#steamvr-bindings-for-ovrwip-controller)

## Choosing a model

Start the first camera A/B test with RTMW-M and RTMPose-M Halpe26. Both expose hips, knees, ankles, heels, and toes. RTMW-M also provides detailed whole-body landmarks. Both models can use the same player crop. Keep the raw landmark layout behind an adapter so recorded clips can be compared with identical gait rules. [RTMW paper](https://arxiv.org/abs/2407.08634) · [RTMPose model zoo](https://github.com/Tau-J/rtmlib#model-zoo)

Measured on this Linux machine with ONNX Runtime 1.22.1 CPU, three inference threads, one synthetic 256 by 192 input crop, 15 warm-up and 200 timed calls per model. Median / 95th percentile was 20.90 / 22.37 ms for Halpe26 and 21.68 / 23.06 ms for RTMW-M. Capture, person localization, gait recognition, streaming and game load are outside this measurement.

A newer option for a separate 3D experiment is NVIDIA GEM-X. Its monocular body motion pipeline addresses depth and orientation; its weights and geometry assets have their own terms. Compare it if camera angle, occlusion, or waist orientation is the limiting factor in real clips. [GEM-X](https://github.com/NVlabs/GEM-X)

## Test order

1. Verify the [TTWVR VDXR adapter](bridge/README.md) independently. With Windows, Virtual Desktop, VDXR and smooth locomotion active, apply short synthetic forward-axis pulses at 0, 0.35, 0.75, then 0. Confirm two distinct speeds and a stop. Repeat while turning, drawing from a holster and steering and reversing with the movement stick. Test menus and terminate the sender mid-pulse. The prototype uses the game’s 1.1.7 or 1.1.8 OpenXR controller frame. The SlimStep treadmill binding is a separate candidate for other SteamVR games. Input delivery and stopping were verified on the Windows Megaton save. Combined movement and wrist-menu handling still need headset verification.
2. Compare both models on the same floor-test sequence. Record 60 seconds standing with ordinary head/hand movement, several slow and normal shuffles, abrupt stops, crouching and reaching down, a turn in place, and an occluded foot. Count false starts, missed starts, ankle side swaps, speed ordering and time until neutral. Compare capture and inference rate with TTWVR running.
3. Combine the verified axis with the better walking detector. Keep the shared output game-neutral. Define a separate TTWVR adapter if the game needs special menu or input handling.
4. Optionally adapt holsters after walking is stable. First visualize candidate waist and thigh anchors against TTWVR's existing anchors while leaning and rotating. This needs a calibrated camera-to-VR coordinate transform. Keep the game’s controller grip and draw rules. Fade to the normal TTWVR anchor on lost tracking. Body-driven holsters are a separate opt-in experiment.
