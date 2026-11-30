# TTWVR Field Lights

Throwable R-3 road flares for Tale of Two Realities 1.1.9 and 1.1.8 with ray tracing. Strike a flare with both hands, light your way through a tunnel, or pick up a burning flare and throw it again. Human NPCs can carry and use them too.

**[Download Field Lights for MO2](https://github.com/ethanfel/TTWVR-Field-Lights/releases/download/v1.1.9-r1/TTWVR-Field-Lights.zip)** · [Optional darker interiors](https://github.com/ethanfel/TTWVR-Field-Lights/releases/download/v1.1.9-r1/TTWVR-Field-Lights-Interiors.zip)

## Install

1. Start with a working TTWVR 1.1.9 or 1.1.8 installation with TTW, YUPTTW, xNVSE and JIP LN. Enable **Ray Tracing** in the VR settings.
2. Install the Field Lights ZIP in MO2 and enable **TTWVR Field Lights** and **TTWVRFieldLights.esp**. When updating, choose **Replace** for your existing entry. MO2 shows **1.1.9.1**.
3. If you use Advanced Holsters, disable the old **TTWVR Advanced Holsters - Field Lights r12** patch in the left pane. Field Lights now includes the alternate-slot integration.
4. If you want darker ambient light in Jury St. Tunnels and Goodsprings Cave, install and enable the separate Interiors ZIP.

## Use a flare

- Buy capped flares from Moira or Chet, craft three at a workbench, or look in the Jury St. Station maintenance toolbox. Across the Capital Wasteland and the Mojave, check toolboxes, tool cabinets and industrial metal boxes, including those at Red Racer Factory. Each has a 10% chance to hold a flare. Emergency boxes have a 30% chance. Some human NPCs also carry flares.
- Assign **R-3 Flares** to a TTWVR hotkey with a body holster. Draw with either grip. Grip the cap with your other hand and pull it off to ignite the flare.
- Release your grip to drop or throw it. Grip the burning tube to pick it up again, or point, hold grip and flick to pull it back with TTWVR’s gravity glove. Ignition consumes one flare. Picking it up again continues its burn timer.

## Settings

In `NVSE/Plugins/TTWVRFieldLights.ini`, `FlareMinutes=3` sets the burn time. `NpcMaxLight=35` sets how dark it must be for a human carrying a flare to use it in combat. Under `[Testing]`, `GiveKit=1` grants five capped flares once per save and `Diagnostics=1` writes `TTWVRFieldLights.log` in the game directory.

The experimental CD-4 torch is disabled in this release. Existing torches and batteries can remain in older saves. The upgrade switches off previously lit torches and retires their holster shortcut.

## Build from source

Run `make package TTW_DATA="/path/to/TTW masters" TEMPLATE="/path/to/tincan01.nif" ASSET_PYTHON="/path/to/python"` with Blender and the 32-bit MinGW-w64 C++ compiler installed. Use your game's loose tin can mesh as the collision template. The asset Python environment needs PyFFI, Pillow and NumPy. The verified MO2 archives are written to `build/`.
