# Updating TTWVR add-ons for Frame Gen

TTWVR 1.1.9 has two OpenXR controller polling paths. Physical Walking build 25 kept reporting a ready adapter with Frame Gen on, even as Fallout moved the player using the raw stick. During movement the add-on’s last poll timestamp stopped advancing. Build 26 handles both paths. A Windows headset test with Virtual Desktop’s VDXR runtime confirmed that holding the stick still left the player in place and marching moved them.

## Where to start

Physical Walking and Field Weapons have Windows headset confirmations. The nine other controller-driven add-ons have 1.1.9-r2 test builds. Install the ZIPs for the add-ons you use. If you run Alcohol and Physical Canteen together, update both. [Frame Gen test downloads](https://github.com/ethanfel/TTWVR-mods/releases/tag/frame-gen-input-v1.1.9-r2)

The r2 input tests use simulated controllers under Wine against the stock and Linux-patched TTWVR 1.1.9 DLLs. They cover both input paths, switching modes, forwarding inputs through multiple filters and loss of tracking. Physical headset checks for these nine builds are pending. Use the actions below to check them in game.

| Add-on | Input to check | Gameplay check with Frame Gen on |
| --- | --- | --- |
| Physical Walking | Both paths feed `processFrame`. [Plugin.cpp](../mods/physical-walking/bridge/Plugin.cpp) | Hold the left stick forward. Stand still, march, then stop while continuing to hold it. Only marching should move the character. |
| Field Weapons | Both OpenXR paths report grip presses and releases in 1.1.9-r2. [Host.cpp](../mods/field-weapons/src/Host.cpp) | A Windows headset test confirmed that a weapon drawn from slot 7 drops on grip release with Frame Gen on. The host regression test covers both hands. |
| Advanced Holsters | Grip and trigger modifier. [Plugin.cpp](../mods/advanced-holsters/Plugin.cpp) | Draw the main and alternate items from the same holster. |
| Advanced Sorting | WristBoy’s grip modifier. [Menus.cpp](../mods/advanced-holsters/sorting/Menus.cpp) | Hold grip and change group or sort order in WristBoy. Also check ordinary tab navigation after release. |
| Night Vision Gesture | Hand pose and button edge. [Plugin.cpp](../mods/night-vision/src/Plugin.cpp) | Use left temple + X for the Pip-Boy light and right temple + A with goggles. A held button should toggle once. |
| Bear Traps and Clutter Audio | Bear Traps supplies grips before its jaw filter. Clutter Audio also has a standalone reader. [TrapInput.cpp](../mods/clutter-distractions/src/TrapInput.cpp) · [ClutterInput.cpp](../mods/clutter-distractions/src/ClutterInput.cpp) | Open a placed trap with both hands and release. Strike held clutter with Clutter Audio alone, then repeat with Bear Traps enabled. |
| Field Lights | Flare grips, reserved inputs and release. [Input.cpp](../mods/field-lights/src/Input.cpp) | With ray tracing enabled, draw a flare, pull its cap with the other hand, release it, and pick it up again. |
| Physical Lockpicking | Controller frames, input suppression and haptics. [HostInput.cpp](../mods/physical-lockpicking/src/HostInput.cpp) | Draw the kit, insert the pin, turn the screwdriver and feel resistance. Check live and close-up play, then exit and use the ordinary controls. |
| Physical Canteen and Alcohol | Both packages ship `TTWVRPhysicalCanteen.dll`. Their controller filters apply drift and participate in view effects. [Canteen tracking](../mods/physical-canteen/src/Tracking.cpp) · [Alcohol tracking](../mods/alcohol/src/Tracking.cpp) | Check drinking/saving and the configured visual and hand effects separately. Test each package alone and verify which DLL wins when installed together. |

**Other packages.** Readable Books reads held-object state on the game loop. OBS Control handles Pip-Boy menu actions. Smoke-test page turning and an OBS menu action with Frame Gen on. The offline Holster Editor, Field Lights interiors package and RT Spotlight renderer probe have no controller poll to port. [Readable Books](../mods/readable-books/src/WorldBooks.cpp) · [OBS Control](../mods/obs-control/src/Plugin.cpp)

## Port one controller reader

1. **Identify the host.** Walking checks the 32-bit TTWVR 1.1.9 image timestamp `0x6b0b6d02`, image size `0x208a000` and instruction signatures. Its OpenXR table is at RVA `0xd82bd0`. These values apply to the verified build. Check a new host before adding it to an add-on’s layout table.
2. **Cover both calls.** Regular play uses slot **6**, with signature `bool __thiscall(self, Frame*)`. The Frame Gen path uses slot **36**, with signature `bool __thiscall(self, int64_t displayTime, Frame*)`. Walking verifies the timed call site starting at RVA `0x85655f`. Forward the full 64-bit display time. The verified layout is for OpenXR on 1.1.9. Retain existing OpenVR and older-host handling.
3. **Share the gameplay logic.** Give each slot its own typed pointer to the handler already installed there. Call that handler once, process the returned frame once, and return its original result. Keep the add-on’s existing checks for frame validity, tracked hands, menus and ownership of buttons. If the timed signature fails validation, keep the standard path available and report the missing Frame Gen support. See `poll`, `timedPoll`, `processFrame` and `attachPoll` in [Physical Walking](../mods/physical-walking/bridge/Plugin.cpp).
4. **Test the chain.** First exercise the add-on alone. Then enable another controller add-on and repeat. For a held action, test pressing, holding, releasing and tracking loss. Confirm that a stale sample cannot sustain an action and that another add-on still receives its inputs.

The nine r2 test builds share the controller adapter. It checks the host’s scheduled-input flag before processing a sample. This prevents an ordinary poll during Frame Gen from clearing a held grip or applying a second action. The first valid frame on each path writes `controller_input path=standard` or `controller_input path=frame_gen` in the add-on log. Canteen and Alcohol start their filter when a drinking effect first needs it. Clutter Audio uses the Bear Traps log when sharing its grip provider. [Shared adapter](../shared/ControllerPoll.h) · [32-bit host regression](../shared/tests/ControllerPoll.cpp)

## Verify and publish

Load a save and repeat the same action with Frame Gen **off → on → off** in the same session. Record the add-on build, runtime, Frame Gen transitions, which callback actually received valid frames, and the gameplay result. For Walking, look for `walking_input path=standard` and `walking_input path=frame_gen`. Compare `poll_tick`, raw stick, `stick_out` and player position during each phase. The simulated Proton test exercised the standard path even when Frame Gen was requested. The Windows VDXR headset trace provided the timed-path evidence.

Release each verified add-on independently. Package its usual files, check the DLL inside the ZIP against the tested binary, and attach the versioned ZIP to a published release. The repository workflow updates the permanent player download. Verify that its SHA-256 matches the versioned asset. [Download workflow](../.github/workflows/current-downloads.yml)
