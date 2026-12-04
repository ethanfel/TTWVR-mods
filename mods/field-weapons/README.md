# TTWVR Field Weapons

On TTWVR 1.2, grab a loose weapon with either hand and use TTWVR’s normal firing and reloading controls. Field Weapons adds impact damage and stagger to thrown weapons, a sound when ammunition goes back into the pouch, and an optional empty-pistol throw for human enemies.

## Install

1. Install Tale of Two Realities VR, xNVSE and JIP LN NVSE. Enemy pistol throws also require kNVSE.
2. **Install only one edition of Field Weapons (Standard or Classic).** Each ZIP is a complete add-on for TTWVR 1.2.

   | Edition | Weapon handling | Download |
   | --- | --- | --- |
   | Standard | TTWVR handles drops through its **Drop Weapons** setting. | [Standard ZIP](https://github.com/ethanfel/TTWVR-mods/releases/download/current/TTWVR-Field-Weapons.zip) |
   | Classic | Field Weapons handles grip-release drops, throws, and physical holstering using the 1.1.9 controls. | [Classic ZIP](https://github.com/ethanfel/TTWVR-mods/releases/download/current/TTWVR-Field-Weapons-Classic.zip) |

3. Install the ZIP you chose with your mod manager, or extract it into the game’s `Data` folder. If you switch editions in MO2 later, disable the old edition before enabling the new one.

## Classic on TTWVR 1.2

Classic switches **Drop Weapons** off in memory at startup. To switch back, enable Standard in place of Classic and restart. TTWVR reads your saved preference again.

In Classic, grab a loose weapon with either hand, fire or reload normally, and release grip to drop or throw. A weapon drawn from a numbered holster can be thrown the same way. To keep a field pickup, pass your hand through a numbered holster and release within two seconds. A weapon marked **[Yours]** returns to its original slot when returned at any enabled holster. A/X stays available for reload controls.

Power Fists, knuckles and other hand-to-hand weapons stay equipped when you open your hand after a pickup or holster draw. To put one away, squeeze grip inside a numbered holster. An owned fist returns to its original slot. Punch with the hand that drew the Power Fist or The Shocker. You can release grip between punches. In Classic 1.2.0-r13, assign two Power Fists (or a Power Fist and The Shocker) to separate numbered holsters. Draw one with each hand. Squeeze grip at a holster with the hand you want to put away. You can also drop it through the Pip-Boy inventory.

In **Classic 1.2.0-r10**, you can draw a Power Fist or The Shocker and a gun from opposite holsters in either order. The glove also works when you pick up a loose gun with the other hand. Use the gloved hand to handle the magazine, return ammo to the pouch or work the slide. Release the magazine or slide to punch again.

With a Power Fist or The Shocker on one hand, use the free hand to draw from either holster bank. Grip for MAIN or hold trigger and grip for ALT. Mines and grenades use TTWVR’s normal handling. An ALT weapon returns on release.

Classic uses `Data/NVSE/Plugins/TTWVRFieldWeaponsClassic.ini` and starts with [the recommended settings below](#my-recommended-settings).

For a body alignment issue after loading a save, set `BodyTrackingTrace=1` under `[Diagnostics]` in the Classic INI and restart. Reproduce the issue and check `Data/NVSE/Plugins/TTWVRBodyTracking.log`. The previous session is kept as `TTWVRBodyTracking.previous.log`. Set the option to `0` to stop recording.

## Standard on TTWVR 1.2

**Field Weapons 1.2.0-r3** fixes two problems with TTWVR’s native handling.

- Dropped weapons check for solid floors and ledges while the game hands them over to physics.
- To store rounds from a field weapon, move the held magazine into your ammo pouch and release grip. The magazine can reach the pouch even when your hand is just outside its radius.

| To do this | In game |
| --- | --- |
| Drop or throw a holstered weapon | Turn on **VR Settings → Drop Weapons**. Draw the weapon and release grip away from your holsters. |
| Store a weapon | Use TTWVR’s holsters or backpack. |
| Hit an enemy with a thrown weapon | Throw fast enough for a solid hit. Weapon weight and impact speed determine damage. Larger targets resist stagger. A gentle release does no damage. |
| Disable enemy throws | Set `ThrowEmptyPistols=0` under `[NPC]` in `TTWVRFieldWeapons.ini` and restart. |

A weapon dropped from your numbered holster displays **[Yours]** on the ground. Filling its slot with another item clears the label. For a weapon already on the ground when upgrading from r1, holster it and drop it again to add the label.

A pistol thrown by an enemy stays empty when you pick it up, even if you carry matching ammunition. Releasing a loose weapon lets Fallout finish the drop before it restores your previous weapon.

Standard delegates grip release to TTWVR. Classic and the 1.1.7–1.1.9 builds provide the A/X shortcut, grace timer and holster-slot options described below.

## TTWVR 1.1.7–1.1.9 controls

| Action | Control |
| --- | --- |
| Pick up and use | Grab with either hand, or point at a distant weapon, hold grip and flick it toward you. Keep grip held after the catch to use the weapon. |
| Drop or throw | Release grip. Your hand’s motion determines the throw. |
| Keep | While gripping, hold **A** on the right hand or **X** on the left for **one full second**. Keep the button down as you release grip. |

A/X still operates TTWVR’s native controls. On the 10mm pistol it can eject the magazine. Release A/X before releasing grip to drop or throw after using that control.

Dropping a gun leaves its loaded rounds with it. On TTWVR 1.1.8 and 1.1.9, a 10mm pistol dropped with a loaded magazine and an empty chamber still needs to be chambered after pickup. Pulling the trigger while the chamber is empty keeps every round in the magazine.

To store ammunition separately, eject the magazine and pick it up. Returning rounds to the ammo pouch plays that ammo type’s pickup sound. On a 10mm pistol the chambered round stays in the gun. Dropping a borrowed weapon restores your previous one when its inventory copy can be identified. Condition and installed mods stay with the dropped weapon.

You can borrow one weapon at a time. Quest weapons, scripted pickups and explosives follow TTWVR’s ordinary pickup behavior. Saving while holding a borrowed weapon keeps it in your inventory when that save is loaded.

A thrown weapon damages the first NPC or creature it physically hits. Heavier weapons and faster impacts deal more damage. Gentle drops are harmless, and the weapon stays in the world for you to pick up again.

A hard hit can also stagger the target once. Wider, taller actors resist lighter throws. For example, a thrown pistol can stagger a raider while a super mutant takes a heavier or faster throw. The target plays a brief hit animation if its skeleton has a compatible one.

## TTWVR 1.1.7–1.1.9 INI settings

Edit `Data/NVSE/Plugins/TTWVRFieldWeapons.ini` and restart the game. With the defaults, you can throw weapons you pick up in the world. Weapons drawn from your holsters use the usual TTWVR controls.

| Section | Setting | Default | In-game behavior |
| --- | --- | --- | --- |
| `[Holsters]` | `HoldToKeep` | `1` | To keep a weapon, hold **A** (right hand) or **X** (left hand) for one second. Keep the button pressed as you release grip. |
| `[Holsters]` | `ThrowableWeapons` | `0` | Draw a weapon from a numbered holster and release grip to drop or throw it. The dropped weapon shows **[Yours]** and remembers its slot. |
| `[Holsters]` | `PhysicalHolstering` | `0` | Release grip inside a numbered holster to store a field pickup there. The previous item stays in inventory. To return a **[Yours]** weapon, use its original holster. |
| `[Holsters]` | `HolsterGraceSeconds` | `0` | With physical holstering on, sets how long the last holster you touched accepts a grip release. At `0`, release inside the holster. Fractional seconds work. |
| `[Holsters]` | `ReturnOwnedAtAnySlot` | `0` | With `PhysicalHolstering=1`, release a **[Yours]** weapon at any enabled holster to send it home. For example, returning a slot 7 pistol at slot 6 sends it to 7 and keeps the item in slot 6. |
| `[NPC]` | `ThrowEmptyPistols` | `1` | Human opponents can throw an empty pistol at close range once they run out of spare ammo. Requires kNVSE Animation Plugin. |

If you drop your pistol and assign a field pickup to its slot, the dropped pistol loses its **[Yours]** label. You can pick it up and assign it to a different slot.

### My recommended settings

I use physical holsters to keep weapons and leave A/X free for TTWVR’s usual controls.

| Section | Setting | Value | In-game behavior |
| --- | --- | --- | --- |
| `[Holsters]` | `HoldToKeep` | `0` | Turns off the A/X hold-to-keep shortcut. You can still use A/X to eject a magazine. |
| `[Holsters]` | `ThrowableWeapons` | `1` | Draw your own weapon and release grip to drop or throw it. Passing through a holster on the way back gives you the release window below. |
| `[Holsters]` | `PhysicalHolstering` | `1` | To keep a weapon you found, release it in a numbered holster. The previous item stays in your inventory. |
| `[Holsters]` | `HolsterGraceSeconds` | `2` | Pass your weapon hand through a holster, then release grip within two seconds to store it. The initial draw from that holster does not start the timer. |
| `[Holsters]` | `ReturnOwnedAtAnySlot` | `1` | Release a weapon marked **[Yours]** at any enabled holster to send it back to its original slot. |
| `[NPC]` | `ThrowEmptyPistols` | `1` | Nearby human enemies can throw an empty pistol when they run out of spare ammo. Requires kNVSE. |

For example, if slot 6 holds a Stimpak, returning your slot 7 pistol there keeps the Stimpak in slot 6. Storing a pistol you just found there gives the pistol slot 6 and leaves the Stimpak in your inventory.

## Field Lights and Advanced Holsters

On 1.1.9-r1, Field Lights includes alternate-slot support. The [Advanced Holsters guide](../advanced-holsters/README.md) covers setup.

On older versions, you can keep a pistol and an R-3 flare in the same holster with Field Weapons **1.1.8-r11**, Advanced Holsters **r3**, and Field Lights **r12**. In MO2, place the [r12 flare patch](https://github.com/ethanfel/TTWVR-Advanced-Holsters/releases/download/v1.1.8-r2/TTWVR-Advanced-Holsters-Field-Lights-r12.zip) below Field Lights so its DLL wins.

Assign the pistol as the main item and **R-3 Flares** as the alternate. Grip and pull to draw the pistol. Hold trigger as you grip to draw the flare. With `ThrowableWeapons=1`, release the pistol away from a holster to drop or throw it. Return a capped flare to the holster you drew it from.

## NPC combat

A human opponent can throw their equipped pistol at a visible target within about five metres when the magazine is empty and they have no compatible spare ammo. Enemies with rounds to spare can reload normally. Companions keep their weapons. Miniguns and missile launchers fall outside this rule.

The pistol leaves the NPC’s hand during the throwing animation. It stays empty when picked up. An NPC who finds more ammo can reload it and throw it again after firing the last round. You can dodge it and pick it up where it lands. A hit uses the same weight and speed rules as a player throw.

## Build

Both editions need MinGW-w64’s i686 C++ compiler, a native C++ compiler and `zip`. Run `make package` for Standard.

For Classic, point `TTWVR_MESHES` at the installed `meshes` directory containing `weapons/hand2hand/powerfist.nif`, `weapons/hand2hand/powerfistrigid.nif` and `characters/_male/skeleton.nif`. Use a Python environment with NumPy and PyFFI to generate the two wearable meshes.

```sh
make classic TTWVR_MESHES="/path/to/meshes" ASSET_PYTHON="/path/to/venv/bin/python"
```

The mod-manager ZIP is written to `build/`. The source code is licensed under GPL-3.0-only.
