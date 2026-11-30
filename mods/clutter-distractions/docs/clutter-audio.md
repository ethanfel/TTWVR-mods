# Clutter Audio

Distract nearby enemies with the sound of thrown or struck objects. [Download Clutter Audio 1.1.9-r1](https://github.com/ethanfel/TTWVR-mods/releases/download/v1.1.9-r1/TTWVRClutterAudio-1.1.9-r1.zip).

## Install

Release names follow the TTWVR version and add-on revision. Both ZIPs in this release support TTWVR 1.1.7, 1.1.8, and 1.1.9.

Requires Fallout New Vegas 1.4.0.525, xNVSE 6.3+ and JIP LN NVSE.

1. Close Fallout. Install the ZIPs you want with your mod manager and enable them in your VR profile. For a manual install, extract each ZIP into `Fallout New Vegas/Data`.
2. If you installed **Bear Traps**, enable **`TTWVRClutterDistractions.esp`**. Clutter Audio loads automatically through xNVSE.
3. Start Fallout and load your save.

**Upgrading from the combined mod or a test build?** Replace the older packages. Disable anything that still supplies `NVSE/Plugins/TTWVRClutterDistractions.dll`, including the old equip patch or bundled audio test room. Bear Traps keeps the original ESP and form IDs so existing traps and holster assignments carry over. Copy your customized `TTWVRClutterDistractions.ini` into the new Bear Traps mod if you changed its settings.

## In game

Grab a loose object and release your grip during the swing to throw it. Open a still hand to drop it. You can also make noise by walking into loose clutter or striking an object in your hand.

## Logs and source

The add-on writes `Data/NVSE/Plugins/TTWVRClutterAudio.log` after loading a save. See the [shared build instructions and license](../README.md#logs-and-source).
