# Holster Reach Calibrator

A standalone Windows x64 OpenXR app for practicing eight body holsters. Each draw uses the reaching hand's path and a fresh grip at the destination.

## Use

1. Connect the headset and open **Holster Reach Calibrator** on the Windows desktop. Face forward with your hands relaxed, then squeeze either grip for first-time training.
2. Use the hand named on the screen. On the first pass, let that arm hang by your side and move your hand about 10 cm (4 in) forward. On the second pass, bend your elbow and hold your hand in front of your belt. On the third, raise your hand in front of your chest.
3. First, squeeze the grip on the side of that controller to mark your start. When step 2 appears, release the grip, reach for the body location on screen, then squeeze and release the same grip there. Each pass covers 13 hand-to-slot combinations, for 39 recorded paths. If hand tracking drops during a reach, the panel asks you to repeat it.
4. During the shuffled test, start wherever you like and **squeeze only at the destination**. It scores 13 new reaches and four ordinary grips. Right grip at the results opens free practice. Esc exits on the desktop.

During the test and free practice, the reaching controller taps once when it recognizes a holster. You can pause there before squeezing. For a second grab, release the grip, slide that hand sideways about 3 cm (1¼ in) along your body and squeeze again after the tap. Either sideways direction works when two trained paths agree on the location. A missed test draw offers one retry. The left index trigger skips it, and only the first draw counts toward the score.

During training, press the **left index trigger** to undo the previous reach. If you have marked a start and are still recording, it resets that start first.

To redo a saved reach, face forward and press the **right index trigger** at startup. This also works during a test, at the results, or in free practice. The picker opens on the clearest outlier when two samples agree and the third ended far away. Use the index triggers to browse, **right grip** to select, or **left grip** to leave. Record the two steps as usual. The calibrator replaces that single sample and starts a fresh test. Either index trigger cancels an unfinished replacement.

| Holster | Drawing hand |
|---|---|
| Left thigh | Left |
| Right thigh and right shoulder | Right |
| Left chest, right chest, left belly, right belly and lower back | Either |

The app learns your controller positions and approach paths separately for each hand. Distances are measured in metres from the headset. A saved chest path that overlaps the opposite chest and disagrees with both of its own side’s other paths is excluded from matching. You can still redo it in the picker. It compares the final position and the shape of the approaching path at 5 cm intervals over up to 60 cm. With your arm extended in front of you, pull back to either side of your chest and squeeze there. The calibrator can recognize this approach when two saved reaches agree on the destination. You can turn during practice. If tracking was lost through a turn, relax your hands at your sides and briefly look straight ahead to recover your heading.

Your finished calibration is saved in `%LOCALAPPDATA%\TTWVR\Holster Reach Calibrator\profile-v2.txt`. The previous four-region calibration used a different format, so this layout needs one new training run. On later launches, right grip tests the saved profile and left grip retrains it. The same folder holds the session results and body-relative controller trajectories.

## Build

With a MinGW-w64 x64 compiler and the extracted Khronos Windows OpenXR loader package, run the following from this folder. Set `SDK` to the extracted SDK directory.

```sh
x86_64-w64-mingw32-g++ -std=c++17 -O2 -static -s -I"$SDK/include" Main.cpp SelfTest.cpp "$SDK/x64/lib/openxr_loader.lib" -ld3d11 -ldxgi -lgdi32 -luser32 -o HolsterReach.exe
```

Place `x64/bin/openxr_loader.dll` next to the executable. Run `HolsterReach.exe --self-test` for the synthetic tests or `HolsterReach.exe --probe` to identify the active runtime. The Windows build uses the [Khronos OpenXR loader](https://github.com/KhronosGroup/OpenXR-SDK-Source/releases/tag/release-1.1.65).

