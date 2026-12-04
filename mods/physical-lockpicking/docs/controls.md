# Lockpicking controls

## Bind the holster

Highlight **Items → Misc → Bobby Pin**. Either menu assigns the same body holster.

| Menu | Assign a slot |
| --- | --- |
| WristBoy | Keep your other hand near the wrist screen. Click the right stick, tilt toward a slot, then return it to center. |
| PauseBoy | Hold **Hotkey**, choose a wheel direction, then release **Hotkey**. |

Place the holster within reach of both hands. To move it, hold grip on its sphere for three seconds, carry it, then release. Grip with your other hand while carrying it to resize.

## Pick and turn

Draw the pin first and the screwdriver second. Bend and insert the pin, then seat the screwdriver. As you face the lock, a **left-mounted or centered door lock turns clockwise**. A **right-mounted door lock turns counterclockwise**. Containers turn clockwise. Matching keys use these same directions.

By default, a 45° wrist twist turns the plug fully. Hold your wrist still to keep your progress. If you feel resistance, ease back and adjust the pin. Pull the blade out to release it. A replacement pin on the same lock keeps the same sweet spot.

## Close-up controls

- Stow both tools and activate the lock to use the pin box and screwdriver tin. Switch on your Pip-Boy light beforehand to illuminate the tools. Press **B** on the right Touch controller to leave.
- If you own the key, activate the lock or tap trigger beside its keyhole. The key replaces the tools. Pick it up with either hand, or draw it from your bound holster. Key close-up also works with no holster, no pins and zero Lockpick skill. To leave a key close-up early, release grip and tap trigger beside the keyhole.

## Force a lock

1. In twist mode, seat the screwdriver and ease off the torque. Leave the pin parked or stowed.
2. With your free hand open, tap the butt of the handle from behind and draw your hand back. A metallic click and a pulse in both controllers confirm that the screwdriver seated 12 mm deeper.
3. Twist a fresh 15° in the opening direction to attempt **Force Lock**. Pull the screwdriver back before twisting to cancel.

The hover label shows the starting chance when it is above zero. A failed attempt can jam the lock.

## Settings

Edit `NVSE/Plugins/TTWVRPhysicalLockpicking.ini` under `[Ergonomics]` and restart Fallout.

| Setting | Effect |
| --- | --- |
| `DrawToolsByButton=1` | Hold trigger in the holster and pull out a pin, or grip and pull out the screwdriver. Either hand can draw either tool first. Set to `0` for the default pin-first draw. |
| `FullTurnWristDegrees=45` | Degrees of wrist rotation for a full turn. |
| `ScrewdriverMode=0` | Use a sideways push in the lower slot. Set to `1` for the default wrist twist. |
| `MinimumPuzzleLight=0` | Extra close-up lighting is off. Raise the value for more light in dark rooms. |
| `EnableForceLock=0` | Disable the force gesture and odds display. The default is `1`. |
| `ForceLockChanceOverride=-1` | Use Fallout’s odds. For testing, `100` guarantees success and `0` guarantees failure and displays 0% on the label. |

With button-based draw, you can insert and release the pin, then draw the screwdriver with that same hand. To force a live lock, you can draw the screwdriver first and leave the pin in your inventory.

To restore all defaults, close Fallout and delete the addon INI. The addon recreates it at the next launch.

[Back to Physical Lockpicking](../README.md)
