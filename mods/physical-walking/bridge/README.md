# TTWVR movement adapter

The Windows xNVSE addon reads the forward axis on loopback UDP port 37941. It forwards the TTWVR 1.1.7 or 1.1.8 OpenXR controller poll, then offers the camera speed on the left stick Y axis during gameplay. While stepping, push sideways to strafe or forward to add speed. A small fore/aft nudge leaves an established pace steady. Pulling back progressively takes over, with full manual reverse at half travel. Centering immediately returns to your current webcam pace. Combined diagonal input stays within the normal stick range. Lost tracking, menus and expired packets still require a fresh neutral sample. A sender should stream neutral while idle. The movement lease is at most 200 ms. Right-stick turning, controller poses and buttons are passed through.

## Windows test

1. Connect the Quest using Virtual Desktop and launch the **Webcam Walk - VDXR** MO2 profile. Load the copied Megaton save and face clear ground.
2. From the Windows project directory, run the pulse commands one at a time. Each includes a neutral lead-in and stop. Keep your movement stick centered for the first two. Repeat a pulse while strafing, then pull back and release the stick during the pulse to check blending and immediate return.

   ```powershell
   .\.venv-gpu\Scripts\python.exe -m locomotion.pulse --axis 0.35
   .\.venv-gpu\Scripts\python.exe -m locomotion.pulse --axis 0.75
   ```

3. Inspect `NVSE/Plugins/TTWVRWebcamWalk.log` in MO2's Overwrite or in the mod. The addon records whether it attached, the applied axis, and player coordinates during and shortly after each pulse. Test a menu and the wrist Pip-Boy before using continuous input.

To build from Linux, run `make -C bridge all test` with the 32-bit MinGW-w64 C++ compiler installed. Install `build/ttwvr/TTWVRWebcamWalk.dll` as `NVSE/Plugins/TTWVRWebcamWalk.dll` in a profile mod. It uses the retail FalloutNV 1.4.0.525 runtime, xNVSE, JIP LN, and a recognized TTWVR controller layout. The addon checks the host build at startup. Install the DLL update over the existing Webcam Walk mod to keep your rack measurements and tracker calibration.

The tracker reads session distance and TTWVR’s active weapon hand from `WebcamWalkTrip.tsv` beside FalloutNV.exe. The OBS avatar uses the active hand for the drawn gun. With the appearance scripts installed, `WebcamWalkShots.log` in the same directory records the fired and equipped weapon IDs and names. A change of weapon pair is recorded immediately. Repeated shots with the same pair are sampled every five seconds.

## Packet

Use `locomotion.output.Sender` on the game machine. Each datagram is 16 bytes in little-endian order. The four ASCII bytes `WCL1` are followed by unsigned 64-bit Unix time in microseconds at acquisition, then a 32-bit forward float from zero to one. Reordered, expired, future-dated and invalid packets cannot renew the lease. Game-side expiry uses an independent monotonic clock. Build 16 mixes stick input on each controller poll using the latest valid `WCL1` speed. The tracker can still send `WCS1` footfall markers for build 15. The test receiver binds only to loopback.

## Physical and Combined

Build 18 reads tracking-space head height and orientation from the same TTWVR input frame as the movement stick. Physical can run with the game DLL alone. Choose `Mode=Physical` under `[Walking]` in `TTWVRWebcamWalk.ini` or use the desktop selector. The per-user mode takes precedence. Combined accepts an optional 16-byte `WCE1` annotation immediately after `WCL1` with the same acquisition timestamp. The float encodes planted or blocked (1), uncertain (2), or usable camera stride (3). An annotation cannot arm movement or extend the lease. An older camera sender continues to supply camera pace.

Select `Mode=Original` for left-stick direction with headset-driven pace. Run the standalone tester with `--original` to use that same calculation and record raw stick and delivered movement on both axes. The right stick retains its TTWVR behavior.

Run `make -C bridge all test physical-test` to build and check the gait paths. For the Windows standalone tester, put the 64-bit Khronos `openxr_loader.dll` beside `build/ttwvr/PhysicalWalkingTest.exe`. Run it from the project directory. `--probe` checks the active runtime and headset. `--seconds 30` runs a timed test. The Combined test binds exclusively to loopback port 37946 and reads the test camera stream there. It has no Fallout dependency.

## TTWVR 1.1.8 sprint

Click the left stick while moving briskly to use TTWVR’s sprint. Keep `[gait] max_axis = 0.85` for the usual walking range. The adapter sends forward input and passes the stick click through to the game.

On the copied Megaton save with a simulated position-tracked headset, a 0.85 pulse moved at roughly 270 Fallout units/s on clear ground. A stick click during the same pulse raised that to about 370 units/s and spent AP. Sending zero stopped movement and AP began recovering. A 0.35 pulse moved more slowly, and a headset without positional tracking stayed neutral. The avatar also exported gear, face and limb condition from this session.

## TTWVR 1.1.7 headset test

TTWVR 1.1.7 selected VirtualDesktopXR 1.1.0 on a Quest 3. On the copied Windows save, 1.5-second pulses at 0.35 and 0.75 produced approximately 109 and 321 horizontal Fallout units respectively, across separate runs and different terrain. The fast run had ten sampled frames reporting the requested 0.75 and its sampled position stabilized at zero input. One slow attempt during the paired run lost tracked input and stayed neutral even when tracking returned mid-command. A fresh neutral phase rearmed the following fast pulse. These distances demonstrate forward input, not a calibrated speed curve.

Use `python -m locomotion.pulse --probe` for four seconds of eligibility logging with zero requested movement, or `--both` to perform both speeds with a neutral interval. The `tracked` field combines the valid game frame, headset, and left grip pose checks. The receiver tests cover blended movement, menus and the watchdog. Combined movement still needs a headset playtest.

For the optional rack outline, install `bridge/TTWVRWebcamWalk.ini` beside the DLL and `bridge/RackLayer/rack.json` in the adjacent `RackLayer` directory. Enabling the INI requests the explicit OpenXR layer for this game process. The layer uses a stage-space anchor, one static D3D11 texture atlas and loopback UDP port 37942. With HandCorner=2 the first alignment measures the inside of all four posts and saves their relative positions in the INI. With MeasureTopBar=1, two further grip positions set the overhead clearance line. With `MeasureRearPost=1`, two controllers stacked beside the rear upright mark its horizontal position independently. Later sessions need only the rear pair. With HandCorner=1, the layer places the outline at the wall-side post marked with a tracked controller. The second controller can supply the direction along the wall. In webcam mode the tracker aligns each new stage using its saved floor map. The log records `rack=submitted_both_eyes` after the runtime accepts the calibrated outline. See the [alignment steps](../ADVANCED.md#optional-rack-outline-in-fallout).
