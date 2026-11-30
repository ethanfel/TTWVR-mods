# Advanced guide

A single webcam detects alternating foot movement and produces an analog forward speed. The Fallout adapter supports TTWVR 1.1.7 and 1.1.8 through OpenXR, including Virtual Desktop’s VDXR runtime. The preview also runs independently on Windows or Linux.

While stepping, use the left stick to strafe, push forward to add speed, or pull back to retreat. Centering the stick immediately returns to your current webcam pace.

On TTWVR 1.1.8, click the left stick while stepping briskly to sprint. A normal step pace still controls forward speed. Stopping ends movement and lets AP recover.

**Fallout trip** in the tracker and the lower-left corner of the OBS avatar shows horizontal distance traveled during the current game session. It counts both webcam and stick movement using TTWVR’s world scale. Menus, loads and fast-travel jumps are excluded. The counter resets when you restart Fallout. The tracker locates the game through `build/avatar/game.json`.

## Build the addon

On Linux, install GNU Make, a C++17 compiler, 32-bit MinGW-w64 C++, the OpenXR development headers, and Python 3. Run `make -C bridge test release` from the project directory. The installable archive is `build/ttwvr/TTWVR-Physical-Walking.zip`. The plugin retains its original DLL filename so installing over an earlier build replaces the same plugin. The game and external pose models are separate dependencies.

## Lone Wanderer stream avatar

With the tracker running on the streaming PC, add an OBS **Browser** source using `http://127.0.0.1:37943/`. Use 720 × 960 at 30 fps for a portrait overlay. To send the avatar by itself to Discord, choose that source under **OBS Virtual Camera settings → Output Type → Source**, start the virtual camera, then select **OBS Virtual Camera** in Discord.

Your avatar wears your character’s equipped armor and clothing and shows your weapon when drawn. Changing gear updates the same OBS source after you return to gameplay. The tracker builds a private catalog from the active Fallout plugins and resolves meshes and textures from your installed mods. Race, hairstyle, hair color, eyes and head parts come from the game. The avatar uses your player’s FaceGen shape and complexion and follows appearance changes after you return to gameplay. The Pip-Boy attaches to the left forearm. Wearing night vision goggles adds their world model to the face. Your steps drive Fallout’s walking animation and your head and arms follow the webcam. OBS shows the animated model and the session distance. The tracker shows a skeleton on black.

Injury effects appear on the OBS avatar during gameplay. Blood builds up on damaged body regions, and a crippled leg takes shorter steps. An injured arm is held closer to the body at rest. Healing updates the same source. The tracker sends the player's usual walking input throughout.

### Enable equipped gear on a fresh installation

1. In the tracker environment, install `PyFFI==2.2.3` and `Pillow`. Run `npm ci --prefix avatar` from the project directory.
2. Run `python tools/prepare_avatar.py "/path/to/Fallout New Vegas/Data"` using the stock game Data folder. This prepares the fallback avatar, skeleton and gait.
3. Install the contents of `bridge/appearance` as a mod alongside Webcam Walk. Its `NVSE` directory belongs under the virtual game Data directory. Place `WebcamWalkAvatarFace.dll` in that mod’s `NVSE/Plugins` directory for the custom face. A source build produces it with `make -C bridge ../build/ttwvr/WebcamWalkAvatarFace.dll`. The reporters use xNVSE and JIP LN NVSE.
4. Create `build/avatar/game.json` on the tracker PC. For MO2, use the stock Data directory and the profile you launch. Forward slashes work on Windows.

   ```json
   {
     "data": "C:/Games/TTW Stock/Fallout New Vegas/Data",
     "profile": "C:/Games/The Best of Times/profiles/Tale of Two Realities"
   }
   ```

   For a flat Data installation, replace `profile` with `"plugins": ["FalloutNV.esm", "..."]` and list your active plugins in load order.
5. Enable `[avatar]` in the tracker settings, start Webcam Walk and load your save. The first visit builds `gear-catalog.json`. The tracker checks for equipment changes twice per second and watches the profile for load-order changes. `build/avatar/gear.log` lists unresolved assets. The last successfully rendered outfit remains available between sessions.

## Physical Walking Test

On Windows, connect Virtual Desktop, open **Physical Walking Test**, choose **Physical**, **Combined**, or **Original (stick)**, and click **Start headset test**. The standalone application opens a VR test lane. Stand still briefly, march, turn and stop. The blue meter shows headset pace, amber shows camera pace, and green drives the moving floor. Face **START**, then physically turn toward **RIGHT**, **BACK** or **LEFT**. The floor follows your headset heading as you march. Turning with your feet planted changes the heading alone. The CSV records heading in degrees clockwise from START, distance walked, and position in metres right and forward from START. Recentering begins a new segment. Press **Esc** on the PC or click **Stop test** in the desktop window to finish. Each run writes a CSV under `recordings/physical`.

**Physical** uses only the headset. **Combined** also opens the Elgato tracker, uses your existing RTMW3D calibration, and arms it for the isolated test port. If you have never calibrated RTMW3D, calibrate in the camera window and click **Arm walking**. Close a previous camera tracker before using Combined so the Elgato is available. Camera traces go to `recordings/physical-camera`.

**Original (stick)** follows the controls from Physical Walking 1.1 for Blade & Sorcery. Point the left stick forward, backward, sideways or diagonally while marching. Vertical headset motion sets your pace. Centering the stick stops immediately. On TTWVR 1.1.8, stronger steps gradually increase the native sprint bonus up to 35%. Set `FullSprintPace` to tune the effort at top speed and `SprintConsumesAP=0` for a free physical sprint. The standalone lane uses the same speed curve.

Selecting Original creates `%LOCALAPPDATA%\WebcamWalk\original-walking.ini`. Raise `VelocitySensitivity` for more speed from smaller steps. `StrideSmoothingMs` defaults to `220` to even out speed between footsteps. Set it to `0` to restore the original response. Adjust `StickDeadzone` for thumbstick drift, or set `AutoSprint=0` for manual sprint. The file also documents the motion and sprint thresholds. The standalone test reads this per-user file. The game reads `Data/NVSE/Plugins/TTWVRPhysicalWalking.ini` when installed and falls back to the per-user tuning file for earlier installations. Restart the game or switch away from Original and back to reload the settings. An existing mode selection in `walking.ini` takes precedence over the mod INI. Delete the `Mode` entry there to return control to the mod INI.

For gameplay open **Webcam Walk – RTMW3D Preview**, select the mode and click **Use in Fallout**. With **Physical** or **Original**, the installed DLL reads the headset directly when a save is playable. With **Webcam** or **Combined**, arm walking in the camera window. The selector saves the mode in `%LOCALAPPDATA%\WebcamWalk\walking.ini`. Without a user preference the DLL reads `[Walking] Mode` from the installed `TTWVRPhysicalWalking.ini`, then the older `TTWVRWebcamWalk.ini`, and defaults to `Original`.

## Try the camera

Use Python 3.11. From the project directory, create an environment with `python -m venv .venv`, activate it, then run:

```
python -m pip install -r requirements.txt
python -m locomotion.model
python -m locomotion.live
```

Place the camera far enough back to see your hips and both feet. For a short room, turn the camera on its side and press **R** or **L** until the preview is upright. The tracker uses the full height of the turned sensor and saves the rotation with a successful calibration. You can also start with `--rotate 90` or `--rotate 270`. Keep one person in view. Calibration starts from the crop in `settings.toml` and searches across the frame for a clear view of both hips, knees, and feet. During play you can physically turn in place and march facing another direction, including away from the camera. TTWVR uses its usual headset or controller movement direction. The blue box follows you through a turn. Walking can use both knees when one foot is hidden, or both feet when one knee is hidden and the other leg is visible. Once acquired, tracking can continue through a hidden hip using the opposite hip, its shoulder and measured motion from both legs. Repeated vertical lifts can also recover a march when your stance shifts away from the calibrated axis. If the usual stride signal drops during a turn, the tracker can follow the two ankles taking turns moving, including sideways steps. When one leg is hidden, it can use repeated knee bends and ankle lifts on the visible leg. A planted foot or a lost player returns this cue to zero. Shoulders are optional. In Virtual Desktop, point at **Start calibration** in the tracker window and click it with the controller trigger. The keyboard shortcut is **C**. You have ten silent seconds to get into position. Listen on the tracker PC’s audio output. The voice guides you through standing still for four seconds, marching slowly in place for eight seconds, and marching at your normal pace for eight seconds. It waits for a clear view before the first exercise. Brief occlusions preserve progress. After a longer interruption the voice cues you to resume the same exercise. The preview names missing joints. March naturally. The tracker compares foot and knee motion during calibration and follows whichever gives a consistent alternating rhythm. Both cadence and stride size can control speed. The tracker checks each shoe’s ankle, toe and heel against the fixed camera. A deliberate step with one shoe followed by the other can restart a slow walk. When both shoes settle, you can swing your arms in place. At the end the voice tells you to stop. A successful calibration is saved automatically and the tracker stays disarmed. On Linux, voice playback uses `pw-play`, `paplay`, or `aplay`. Windows uses its built-in sound player. Click **Arm walking** to enable movement and **Disarm walking** to stop it. Click **Quit** or close the tracker window to exit. **Space** toggles arming and **Esc** also exits. The first test works without the rack. Use an oblique camera angle if your feet visually overlap. Recalibrate after moving the camera.

To try the higher-resolution walking model, install it once with `python -m locomotion.model rtmw3d-x`, then add `--pose-model rtmw3d-x` to your usual tracker command or set `model = "rtmw3d-x"` under `[pose]` in `settings.toml`. Calibrate walking once for this model. Your camera rotation carries over. Select `rtmw-m` to return to your original calibration.

After 60 seconds without a tracked player, Webcam Walk closes the camera, releases the pose model and disarms walking. Standing still in view keeps tracking active. Click **Resume tracking** in Virtual Desktop or press **Space** to wake it, then **Arm walking** when ready. **P** pauses immediately. Set `idle_timeout_seconds` under `[pose]` in `settings.toml` to change the delay, or use `0` to disable automatic idle.

The preview starts disarmed. To send movement to a game on the same PC, launch the profile with the adapter enabled and use `python -m locomotion.live --send`. Press Space to take control or disarm. On Windows, `--camera-name "Elgato Facecam Neo"` waits for that exact DirectShow device. The tracker prints its selected inference provider and initial live camera timings. The pose model runs locally. Optional `--record session.jsonl` stores landmark samples and timing.

## Optional rack outline in Fallout

Both pose models can show the same measured cage in the tracker window with Fallout closed. Set `game_ini` under `[rack]` in `settings.toml` to the path of your active `TTWVRWebcamWalk.ini`. For an offline copy, place that INI beside the tracker settings as `rack-preview.ini` along with `rack-camera.json`. The preview reads the footprint, pull-up bar and rear upright on startup. The inset shows the saved geometry. When the camera recognizes the saved floor map, the footprint appears around the skeleton and green dots show the tracked shoes in the inset. The in-headset outline uses the normal game launcher and room alignment described below.

Set `Enabled=1` under `[RackGhost]` in `NVSE/Plugins/TTWVRWebcamWalk.ini`, then start the game. `Enabled=0` turns it off on the next launch. `Opacity` starts at 0.055 (5.5%). It sets the opacity of the frame lines, pull-up bar, center cross and amber post during play. Use a value from 0 (invisible) to 1. Calibration instructions keep their own brightness. The four posts, low side and rear rails, overhead frame and pull-up bar appear as thin lines. A small cross marks the center of the floor.

**Measured interior** — Set `HandCorner=2` and load your save. From inside the rack, face the back wall. Hold one controller just inside each back post at waist height. The pulsing marks show the points being sampled. To hide the controller rectangles, set `ShowHandMarkers=0` under `[RackGhost]` and restart Fallout. You can still mark both posts by holding the grips. Start with both grips released, then hold both for one second. The rear posts and connecting line appear. Release both grips, turn around, and repeat at the two front posts. Hands can swap sides when you turn.

The final outline follows the four marked grip centers. Compare it to the steel in passthrough. The INI saves the footprint under `[RackGhostFit]`. On later launches, mark just the two back posts to place the whole outline. To measure all four again, disarm walking and click **Align rack**. The rear center upright has a faint amber stripe so you can recognize the wall side. Set `RearCenterPost=0` for a rack without it.

If the center upright sits behind the rear corners, enable `MeasureRearPost=1`. At **Mark the rear center post**, use passthrough and hold the controllers just in front of the same face of the upright, one about 25 cm above the other. Waist and chest height work. Release both grips, then hold both for one second. The stripe uses the marked position on later launches. To redo it, disarm walking and click **Mark rear post**.

With `MeasureTopBar=1`, the first alignment also prompts for the overhead pull-up bar. Use passthrough to identify the bar. Keep your feet planted and hold the controllers a comfortable clearance below its two ends. Release both grips, then squeeze both for one second. The preview shows the segment between the grip centers. The saved bar follows the rear alignment on later launches. With walking disarmed, **Mark top bar** repeats just that measurement. A headset prompt stays visible until you mark the bar. If the room origin changes or you restart during a retry, mark the rear posts to resume. The separate perimeter frame uses `TopFrameM`. Setting `PullupHeightM=0` hides the pull-up bar.

**Single-corner placement** — Set `HandCorner=1` and load your save. Face the wall at the back of the rack. Hold the left controller just inside the back-left post, at a comfortable height. Release the grip, then squeeze it for one second while looking straight toward the wall. You can use the right controller at the back-right post instead. The floor comes from the headset. Check the outline in passthrough.

For a more accurate angle, mark the back-left post with the left controller and hold the right controller at least 35 cm to its right along the same back edge. Squeeze both grips together for one second. The line between your hands sets the angle. Only the left controller needs to mark a corner. Both controllers should be the same distance in front of the rear rail.

`CornerInsetCm` describes how far the center of the held controller is inside the post centerline along each horizontal axis. It starts at 6 cm. After the outline appears, ordinary grips leave it fixed. To place it again, disarm walking and click **Align rack**. The tracker supplies the spoken cues. Controller placement also works in the game without a webcam map.

**Webcam placement** — Set `HandCorner=0`. With the tracker closed, run `python -m locomotion.rack` once to mark the four post bases. Repeat if you move the camera or rack. Open Webcam Walk, load your save, face the far wall with your back to the camera and stand still for the voice cue. If alignment times out, lower both hands and raise them above your shoulders to retry.

Keep your headset boundary active. Weights and attachments can extend outside the outline.

In webcam mode, if all four outlines sit to the left or right by the same amount, adjust `CenterRightCm` in the INI. Positive values shift the outline to your right when facing the far posts. The default is zero. The post spacing and heights in the INI are estimates. For a tighter fit, measure between post centers and set `PostWidthM` and `PostDepthM`. Set the adjustable bar heights to match your own rack. The current rack alignment uses the local `--send` route and the TTWVR OpenXR backend. The camera map stays on the tracker computer.

## Record a walking playtest

The Windows playtest shortcut records automatically from **Arm walking** until disarm or exit. Each arm creates a new local file in `recordings/playtests/walk-*.jsonl.gz`. The tracker window shows when recording is active. For other launches, add `--playtest-log recordings/playtests` to enable it. Remove that option to disable it.

Each frame includes the upright pixel positions and confidence of both hips, knees, ankles, big toes, heels and shoulders, even when the detector rejects the frame. The file also includes the crop, timing, missing joints, tracking decisions, step count and forward axis. Playtests also record elbow and wrist positions and the planted-feet decision so you can compare gestures with movement. Only numerical pose and diagnostic information is stored. The arm record contains the landmark order, settings and calibration for replay. A narrow projected hip or shoulder span is a clue to a side-on stance. It cannot establish an exact body heading.

When the tracker and game run on the same Windows PC with `--send`, match frame `tick_ms` to `tick` in `TTWVRWebcamWalk.log`. This is Windows uptime in milliseconds at logging time. Subtract `capture_to_log_ms` to estimate webcam read time. The game samples at roughly 150 ms intervals while armed and reports the physical stick, requested and applied movement, and neutral latch. Build 16 adds `stick_out` for the final blended X/Y axes. Its `forward` field measures the forward input added by the webcam. Bridge build 3 also logs the controller poll timestamp, headset orientation (quaternion in x, y, z, w order) and separate headset and left-grip tracking flags. Headset rotation gives a second clue during turns, including when a leg is hidden. Looking over your shoulder can rotate the headset independently of the body. Virtual Desktop’s **Forward tracking data to PC** can stay off. The webcam supplies the legs, and the game bridge checks ordinary headset and left-controller tracking.

## Test the game separately

The [VDXR pulse test](bridge/README.md) uses two fixed speeds without the webcam. [The interaction plan](INTERACTIONS.md) describes the input rules and the measurements needed for a playtest.

Run the Python regression tests with `python -m unittest discover -s tests` and the C++ regression tests with `make -C bridge test`.

## Linux webcam with a Windows game host

Start an SSH local forward from Linux, running the loopback relay on the Windows guest in the same connection. Substitute the SSH host and Windows project directory for your installation.

```bash
ssh -T -o ExitOnForwardFailure=yes -L 127.0.0.1:37942:127.0.0.1:37942 USER@WINDOWS_HOST 'cmd /c "cd /d %USERPROFILE%\Projects\webcam-locomotion && .venv-gpu\Scripts\python.exe -m locomotion.relay"'
```

In a second terminal, start `python -m locomotion.live --tunnel` on Linux. Calibrate, confirm **SSH connected**, then press Space to arm when ready. Ctrl+C in the SSH terminal ends the relay. The game-side receiver expires old input independently of either machine's clock offset.
