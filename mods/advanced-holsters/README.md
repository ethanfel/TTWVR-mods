# TTWVR Advanced Holsters

Carry two items in the same body holster in Tale of Two Realities VR. For example, grip and pull to draw a frag grenade, or hold trigger and grip the same spot to draw a mine. You can release the trigger as soon as you grip.

## Install

1. Set up Tale of Two Realities VR **1.1.9 or 1.1.8**, xNVSE and JIP LN NVSE.
2. Install the main ZIP in Mod Organizer 2 and enable it. [Download Advanced Holsters](https://github.com/ethanfel/TTWVR-Advanced-Holsters/releases/latest)
3. **Field Lights 1.1.9-r1** includes alternate-slot flare support. Disable the old **TTWVR Advanced Holsters - Field Lights r12** patch when upgrading Field Lights.
4. **Only if you use Field Lights 1.1.8 r12**, install the flare patch below Field Lights in MO2’s left pane so its DLL wins. Keep Field Lights and its ESP enabled. The patch shows **1.1.8.2** in MO2. [Download the Field Lights r12 patch](https://github.com/ethanfel/TTWVR-Advanced-Holsters/releases/download/v1.1.8-r5/TTWVR-Advanced-Holsters-Field-Lights-r12.zip)

## Set up a holster

Assign the first item to a numbered favorite and enable its body holster in TTWVR. In PauseBoy, highlight the second item in **Items**. Hold **Hotkey** as usual and squeeze a trigger to switch the same wheel to **ALT**. Choose a direction and release the direction to assign the item. Keep the trigger held until you confirm. In WristBoy, use the same trigger modifier in the regular favorite picker. Assigning that alternate again clears it. Alternates are saved with your character.

| | Draw |
| --- | --- |
| Main item | Grip the holster and pull away. |
| Alternate item | Hold trigger on the drawing hand, grip the holster, then pull away. |

Each hand gets a short vibration when it reaches an enabled body holster, including while carrying an item back. Adjust `TouchStrength` (0–100, default 65) in `NVSE/Plugins/TTWVRAdvancedHolsters.ini`. Set it to 0 to turn the vibration off.

For a canteen and flares together, assign **Vault 13 Canteen (Drink)** from Weapons as the main favorite and **R-3 Flares** as ALT on the same slot. Carry the original Vault 13 canteen and capped road flares.

With **Field Weapons** holster throws enabled, releasing grip can drop or throw a main-slot gun or melee weapon. An alternate-slot weapon uses TTWVR’s normal holster controls.

With **Physical Lockpicking**, the bobby-pin kit reserves its holster for the pin and screwdriver. Moving the kit frees that slot and restores its previous alternate.

## Pip-Boy inventory sorting

[Advanced Sorting](sorting/README.md) is a separate MO2 download for WristBoy and PauseBoy.

## Build

Run `make package` with 32-bit MinGW-w64, a native C++ compiler and `zip`. This runs the control tests and writes the MO2 ZIP to `build/`. To build the optional flare patch, run `make flare-bridge FIELD_LIGHTS=/path/to/ttwvr-field-lights` against a checkout of [TTWVR Field Lights](https://github.com/ethanfel/TTWVR-Field-Lights).

Licensed under [GPL-3.0-only](LICENSE).
