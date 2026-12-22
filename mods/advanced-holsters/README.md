# TTWVR Advanced Holsters

Carry two items in the same body holster in Tale of Two Realities VR. For example, grip and pull to draw a frag grenade, or hold trigger and grip the same spot to draw a mine. You can release the trigger as soon as you grip.

## Install

1. Set up Tale of Two Realities VR **1.3.4, 1.2, 1.1.9 or 1.1.8**, xNVSE and JIP LN NVSE.
2. Install the main ZIP in Mod Organizer 2 and enable it. [Download Advanced Holsters](https://github.com/ethanfel/TTWVR-mods/releases/download/current/TTWVR-Advanced-Holsters.zip)
3. **If you use Field Lights**, install a version compatible with your TTWVR build. Field Lights has included alternate-slot flare support since 1.1.9-r1. Disable the old **TTWVR Advanced Holsters - Field Lights r12** patch when upgrading Field Lights.
4. **Only if you use Field Lights 1.1.8 r12**, install the flare patch below Field Lights in MO2’s left pane so its DLL wins. Keep Field Lights and its ESP enabled. The patch shows **1.1.8.2** in MO2. [Download the Field Lights r12 patch](https://github.com/ethanfel/TTWVR-Advanced-Holsters/releases/download/v1.1.8-r5/TTWVR-Advanced-Holsters-Field-Lights-r12.zip)

## Set up a holster

Assign the first item to a numbered favorite and enable its body holster in TTWVR. In PauseBoy, highlight the second item in **Items**. Hold **Hotkey** as usual and squeeze a trigger to switch the same wheel to **ALT**. Choose a direction and release the direction to assign the item. Keep the trigger held until you confirm. In WristBoy, use the same trigger modifier in the regular favorite picker. Assigning that alternate again clears it. Alternates are saved with your character.

| | Draw |
| --- | --- |
| Main item | Grip the holster and pull away. |
| Alternate item | Hold trigger on the drawing hand, grip the holster, then pull away. |

Each hand gets one short tap when it enters a holster, including when returning an item. On TTWVR 1.3.4 and 1.2 this replaces TTWVR’s own hover buzz. Set `TouchStrength` in `NVSE/Plugins/TTWVRAdvancedHolsters.ini` to adjust the tap (0–100, default 65). Set it to 0 for silent holster contact. Restart the game after editing.

For a canteen and flares together, assign **Vault 13 Canteen (Drink)** from Weapons as the main favorite and **R-3 Flares** as ALT on the same slot. Carry the original Vault 13 canteen and capped road flares.

On **TTWVR 1.3.4 and 1.2**, the **Drop Weapons** setting controls main-slot weapons. You can also release a loose weapon into an empty main holster. A weapon drawn from ALT returns on grip release, even with Drop Weapons enabled. The trigger chooses the bank when you draw, so you can let go of it while carrying the weapon.

On **1.1.8 and 1.1.9**, Field Weapons supplies optional main-slot throws.

With **Physical Lockpicking**, the bobby-pin kit reserves its holster for the pin and screwdriver. Moving the kit frees that slot and restores its previous alternate.

## Gesture holsters (TTWVR 1.3.4 and 1.2)

Complete the [Windows reach calibrator](calibrator/README.md), set `Enabled=1` under `[Gestures]` in `TTWVRAdvancedHolsters.ini`, and restart Fallout. Face forward as gameplay resumes. Reach, feel the tap, then squeeze. Hold trigger as you grip to draw the alternate. If TTWVR has a gravity-glove pickup target for that hand, the squeeze goes to the glove.

With Field Weapons Classic, release a held gun in a calibrated pocket to stow it. A tap marks contact. From Classic r16, release inside the pocket when stowing a gun you just pulled with the gravity glove. An owned gun goes back to its assigned favorite.

| Favorite | Reach | Hand |
|---|---|---|
| 1 | Right shoulder | Right |
| 2 / 3 | Right / left belly | Either |
| 4 | Lower back | Either |
| 5 / 6 | Left / right chest | Either |
| 7 / 8 | Left / right thigh | Same side |

Set `Trace=1` to record body-relative hand paths, head and palm poses, grip and trigger values, scored candidates at grip/release, and the slot passed to the game's draw handler. Logs and a copy of the calibration for each run are under `%LOCALAPPDATA%\TTWVR\Holster Reach Calibrator\game-logs`. In the TSV, hands are 0 (left) and 1 (right), numbered slots are 1–8 and 0 means no slot. Native gate results are 0/1. Free-play logs record the detected slot. When reporting a miss, include the intended slot and hand. To restore TTWVR's sphere holsters, set `Enabled=0` and restart.

## Pip-Boy inventory sorting

[Advanced Sorting](sorting/README.md) is a separate MO2 download for Pip-Boy and trade sorting, and for crafting from nearby home storage.

## Build

Run `make package` with 32-bit MinGW-w64, a native C++ compiler and `zip`. This runs the control tests and writes the MO2 ZIP to `build/`. To build the optional flare patch, run `make flare-bridge` from this source checkout.

Licensed under [GPL-3.0-only](LICENSE).
