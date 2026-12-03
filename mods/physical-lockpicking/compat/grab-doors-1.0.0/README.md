# Physical Lockpicking and Grab Doors

For TTWVR 1.2, Physical Lockpicking 1.2.0-r1 and Grab Doors 1.0.0.

1. Enable both original mods.
2. Install the compatibility ZIP as a separate mod. Give it higher file priority than both originals. In MO2, place it below them in the left pane.
3. Keep `bBlockGripActivate=1` under `[Grab]` in `TTWVR Grab Doors.ini`. Restart Fallout.

Pick the lock, release grip, then grip the door and swing it. A matching physical key also leaves ordinary grabbable doors closed after turning. Scripted key doors and doors Grab Doors cannot operate use Fallout’s normal key activation. Containers keep their usual interaction.

Disable the compatibility mod to restore the original files. Use this overlay with the listed Grab Doors version because it replaces that mod’s DLL.

## Build from source

From this directory, supply the original mod ZIP and a MinHook source checkout to the build script. It uses Python 3, GNU patch and the i686 MinGW-w64 C and C++ compilers.

```sh
python3 build.py "TTWVR Grab Doors 1.0.0.zip" /path/to/minhook TTWVR-Grab-Doors-1.0.0-Physical-Lockpicking-r1.zip
```
