# TTWVR Physical Walking

Walk in place to move through Fallout. Point the **left stick** where you want to go and march. Your steps set the speed, including when moving sideways or backward. Center the stick to stop immediately.

**[Download the installable ZIP](https://github.com/ethanfel/TTWVR-mods/releases/download/current/TTWVR-Physical-Walking.zip)**

## Install

Start with Tale of Two Realities (TTWVR) **1.3.4, 1.2 or 1.1.7–1.1.9** running through **OpenXR**. Windows and Linux/Proton use the same ZIP. On Linux, install it into the mod profile you already use to launch TTWVR under Proton.

Tested on TTWVR 1.1.9 with Virtual Desktop’s VDXR runtime on Windows, including with Frame Gen enabled. The standard walking path was also tested under Proton with a simulated OpenXR headset.

1. In Mod Organizer 2, choose **Install a new mod from an archive**, select the downloaded ZIP, and enable **TTWVR Physical Walking** in your VR profile. For a manual install, extract the ZIP into Fallout New Vegas’s `Data` folder.
2. Launch TTWVR as usual and load a save. Hold the left stick forward and take a few steps in place. Stick-directed walking is enabled on first launch.

When updating, replace `NVSE/Plugins/TTWVRWebcamWalk.dll` and keep your existing INI. Auto-walk suppression defaults to on if the setting is missing.

## Settings

Edit `NVSE/Plugins/TTWVRPhysicalWalking.ini` inside the installed mod and restart Fallout. For a manual install, the path starts at `Data`.

| Setting | Default | What it changes |
| --- | --- | --- |
| `Mode` | `Original` | Use the stick to choose direction. Choose `Physical` to march forward hands-free. |
| `SuppressAutoWalk` | `1` | Under `[Walking]`, prevents a long left-stick click from engaging auto-walk on TTWVR 1.3.4 and 1.2. Set to `0` to toggle auto-walk by holding the stick clicked for one second. |
| `PaceBasedStealth` | `0` | Under `[Walking]`, set to `1` for quieter upright steps when an NPC cannot see you. Step slowly for the largest reduction. Full pace restores normal footstep noise. Armor weight still matters, and crouching uses normal Sneak rules. |
| `PhysicalJump` | `0` | Under `[Walking]`, set to `1` on TTWVR 1.3.4 or 1.2 to jump in place. Dip briefly and rise briskly. Swinging both hands up allows a smaller hop. You can also keep your hands on a weapon and make a more pronounced hop. Works with the stick centered or held. |
| `VelocitySensitivity` | `2.5` | Raise it to travel faster with smaller steps. |
| `StrideSmoothingMs` | `220` | Evens out speed between footsteps. Set to `0` for the unsmoothed response. |
| `MinimumHeadMotion` | `0.0` | Raise it slightly if small head movements start you walking while the stick is held. |
| `StickDeadzone` | `0.15` | Requires 15% stick travel to choose a direction. Raise it if your stick drifts. |
| `AutoSprint` | `1` | On TTWVR 1.1.8 and later, stepping harder than a full walk starts a sprint. Set to `0` for manual sprint. |
| `GradualSprint` | `1` | Speed rises smoothly from full walk to TTWVR’s full sprint (+35%). Set to `0` for a single speed boost. |
| `FullSprintPace` | `2.0` | Full sprint takes twice the effort of a full walk. Lower this to reach top speed more easily (range 1.1–8). |
| `SprintConsumesAP` | `1` | Physical sprint spends AP in proportion to the speed bonus. Set to `0` to run on your own stamina. Manual sprint and other actions keep their usual AP costs. |
| `SprintVelocity` | `4.0` | Step velocity needed to trigger the single boost when `GradualSprint=0`. |
| `SprintDelayMs` | `0` | Milliseconds the sprint threshold must be met before automatic sprint starts. |

The tuning values under `[Original]` apply to stick-directed walking. With `SprintConsumesAP=0`, physical sprint also works with an empty AP bar.

Inspired by ryansmith1129’s [Physical Walking for Blade & Sorcery](https://www.nexusmods.com/bladeandsorcery/mods/13940). [Advanced guide](ADVANCED.md) · [GPL-3.0-only](LICENSE)
