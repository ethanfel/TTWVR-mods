# TTWVR Field Weapons

Use loose weapons or throw them. Heavier, faster throws can stagger enemies.

## Install on TTWVR 1.3.4 or 1.2

**[Download Classic (recommended)](https://github.com/ethanfel/TTWVR-mods/releases/download/current/TTWVR-Field-Weapons-Classic.zip)**

TTWVR has its own **Drop Weapons** option since 1.2. Classic turns it off during play and handles grip-release throws and holster returns itself. It also lets you wear a Power Fist on each hand.

Install **one edition** with your mod manager or extract its ZIP into `Data`. Requires xNVSE and JIP LN NVSE. Enemy pistol throws also require kNVSE.

<details>
<summary>Standard edition for TTWVR’s native drop controls</summary>

Choose Standard if you prefer TTWVR’s **VR Settings → Drop Weapons** and native holsters. If you switch editions, disable the previous one first. [Download Standard](https://github.com/ethanfel/TTWVR-mods/releases/download/current/TTWVR-Field-Weapons.zip)

</details>

## Classic controls

| Action | What to do |
| --- | --- |
| Switch hands | Grip the gun with your free hand, then release the first hand. The gun keeps its ammo and chamber state. |
| Catch a loose weapon | Use the gravity gloves to pull it toward you and grip as it reaches your hand. |
| Throw a gun | Release grip away from a holster. |
| Holster a gun | Touch a holster and release within 2 seconds. **[Yours]** returns home. A field pickup takes that slot and the previous item stays in inventory. |
| Store ammo (both editions) | Release the ejected magazine at your ammo pouch. |

### Unarmed weapons

| Action | What to do |
| --- | --- |
| Wear or stow a fist weapon | Power Fists and knuckles stay on when you release grip. Squeeze grip inside a numbered holster to stow. |
| Dual-wield Power Fists | Put two Power Fists (or one and The Shocker) in separate holsters. Draw one per hand. |
| Use a glove and gun | Draw in either order. Use the gloved hand for the magazine or slide. Release to punch again. |
| Attack in VATS | Left glove equipped? Release and press the left trigger to queue a punch. With a gun equipped, VATS uses the gun. |

<details>
<summary>INI settings and recommended values</summary>

Edit the INI under `Data/NVSE/Plugins/` and restart. These are the recommended values shipped in `TTWVRFieldWeaponsClassic.ini`.

| Section | Setting | Value | Effect |
| --- | --- | ---: | --- |
| Holsters | `HoldToKeep` | 0 | Leaves A/X free. At 1, hold A/X for a second while releasing grip to keep a weapon. |
| Holsters | `ThrowableWeapons` | 1 | Lets you throw a gun drawn from a numbered holster. |
| Holsters | `PhysicalHolstering` | 1 | Stores a field pickup in the touched holster. |
| Holsters | `HolsterGraceSeconds` | 2 | Seconds to release after leaving the holster. At 0, release inside it. After a gravity-glove catch, release inside the holster to stow with the catching hand. |
| Holsters | `ReturnOwnedAtAnySlot` | 1 | Any holster can send a **[Yours]** gun home. At 0, use its original holster. |
| NPC | `ThrowEmptyPistols` | 1 | Nearby human enemies can throw an empty pistol when out of spare ammo. |

Standard uses `TTWVRFieldWeapons.ini` for `[NPC]` and TTWVR’s own settings for holsters.

</details>

<details>
<summary>Compatibility, diagnostics and building from source</summary>

- With [Advanced Holsters](../advanced-holsters/README.md), grip to draw MAIN or hold trigger and grip to draw ALT. If you use calibrated return gestures, releasing grip at the gesture’s destination selects that holster. [Field Lights](../field-lights/README.md) includes alternate-slot flare support.
- To record a Classic body alignment issue, set `BodyTrackingTrace=1` under `[Diagnostics]`, restart and reproduce it. Find `TTWVRBodyTracking.log` beside the INI. Set it back to `0` when done.
- Build Standard with `make package`. Both editions need the MinGW-w64 i686 C++ compiler, a native C++ compiler and `zip`. Classic also needs NumPy, PyFFI and the installed meshes for the Power Fist and player skeleton.

```sh
make classic TTWVR_MESHES="/path/to/meshes" ASSET_PYTHON="/path/to/venv/bin/python"
```

</details>

[Archived controls and settings for TTWVR 1.1.7–1.1.9](archive/ttwvr-1.1.x.md)
