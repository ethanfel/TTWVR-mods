# Personal VR Defaults

Press **Y** in **VR Settings** to restore your own preset for all 20 settings in TTWVR 1.3.4 and 1.2. You can still change individual settings while playing. The included preset uses 275% resolution, DLSS Quality, ray tracing on, and frame generation on.

Requires **TTWVR 1.3.4, 1.2 or 1.1.9** on Windows with xNVSE and Mod Organizer 2. [Download the mod ZIP](https://github.com/ethanfel/TTWVR-mods/releases/download/current/TTWVR-Personal-VR-Defaults.zip)

## Set your defaults

1. Close the game. In MO2, choose **Install a new mod from an archive**, select the downloaded ZIP, and tick **Personal VR Defaults** in the left pane.
2. Right-click the add-on in MO2 and choose **Open in Explorer**. Open `NVSE\Plugins\TTWVRPersonalDefaults.ini` in a text editor.
3. Under `[VR]`, change the values after `=`. To use the settings you already play with, open MO2’s **Data** tab and find `NVSE\Plugins\TTWVR\TTWVR.ini`. Copy the values you want from its `[VR]` section into the add-on’s INI. Existing 1.1.9 presets still work. Add `Camera Tracking` and `Drop Weapons` to set their reset values on 1.2, or leave them out to keep the game’s defaults.
4. Save the file and launch the game through MO2. To check your preset, change one setting in **VR Settings**, then press **Y**. The configured settings should return to your saved values. Restart the game after editing the preset again.

For example, to reset to 150% resolution with DLSS Quality, edit these three lines in the supplied INI. [View the complete preset](Data/NVSE/Plugins/TTWVRPersonalDefaults.ini)

```ini
Resolution=150%
Upscaler=DLSS
Upscaler Level=Quality
```

## Accepted values

| INI setting | Values |
| --- | --- |
| `Resolution` | `100%` to `275%` in steps of 5 |
| `Upscaler` | `FSR`, `DLSS` |
| `Upscaler Level` | `Performance`, `Balanced`, `Quality` |
| `Sharpness`, `UI Scale`, `UI Opacity` | `0%` to `100%` in steps of 5 |
| `Fov Render` | `Off`, or `0%` to `100%` in steps of 5 |
| `Turning` | `Snap`, `Smooth` |
| `Turn Speed` | `0` to `100` in steps of 5 |
| `Loot Menu` | `Both`, `Left`, `Right`, `Off` |
| `Spectator View` | `Left Eye`, `Right Eye` |
| `Ray Tracing`, `Frame Gen`, `Full Body`, `VR Scenes`, `Experimental Gore`, `HUD`, `Voice`, `Camera Tracking`, `Drop Weapons` | `On`, `Off` |

If Y still resets to minimum, open `TTWVRPersonalDefaults.log` beside `FalloutNV.exe`. Look for `Applied the personal VR reset values.` If the log reports an unrecognized build or preset, check your TTWVR version and each entry against the table.
