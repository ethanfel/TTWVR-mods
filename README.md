# ![Ethanfel’s TTWVR Mods](assets/banner.svg)

Independent add-ons for **Tale of Two Realities VR** in Fallout: New Vegas. Start with a working TTWVR installation, then choose the mods you want. Each guide includes its requirements, controls, and settings. You can bookmark or share a download link to get the latest release of that mod.

## Add-ons

All listed add-ons support **TTWVR 1.2**.

| Guide | What it does | Download |
| --- | --- | --- |
| [Advanced Holsters](mods/advanced-holsters/README.md) | Two favorites per body holster. | [Mod ZIP](https://github.com/ethanfel/TTWVR-mods/releases/download/current/TTWVR-Advanced-Holsters.zip) |
| [Advanced Sorting](mods/advanced-holsters/sorting/README.md) | Sort inventory, vendor and chest lists. Craft from nearby storage at home. | [Mod ZIP](https://github.com/ethanfel/TTWVR-mods/releases/download/current/TTWVR-Advanced-Sorting.zip) |
| [Alcohol](mods/alcohol/README.md) | Drinking affects vision, balance, and aim. | [Mod ZIP](https://github.com/ethanfel/TTWVR-mods/releases/download/current/TTWVR-Alcohol.zip) |
| [Bear Traps](mods/clutter-distractions/docs/bear-traps.md) | Carry, set, disarm, and repair traps by hand. | [Mod ZIP](https://github.com/ethanfel/TTWVR-mods/releases/download/current/TTWVRBearTraps.zip) |
| [Clutter Audio](mods/clutter-distractions/docs/clutter-audio.md) | Distract nearby enemies with the sound of thrown or struck objects. | [Mod ZIP](https://github.com/ethanfel/TTWVR-mods/releases/download/current/TTWVRClutterAudio.zip) |
| [Field Lights](mods/field-lights/README.md) | Strike and throw road flares to light dark areas. | [Mod ZIP](https://github.com/ethanfel/TTWVR-mods/releases/download/current/TTWVR-Field-Lights.zip) |
| [Field Weapons](mods/field-weapons/README.md) | Throw weapons to damage or stagger enemies. Standard uses TTWVR’s drop controls. Classic brings back the 1.1.9 grip-release and holster controls. | **Install one ZIP**<br>[Standard](https://github.com/ethanfel/TTWVR-mods/releases/download/current/TTWVR-Field-Weapons.zip) or [Classic](https://github.com/ethanfel/TTWVR-mods/releases/download/current/TTWVR-Field-Weapons-Classic.zip) |
| [Night Vision Gesture](mods/night-vision/README.md) | Tap your temple to toggle goggles or your Pip-Boy light. | [Mod ZIP](https://github.com/ethanfel/TTWVR-mods/releases/download/current/TTWVR-Night-Vision-Gesture.zip) |
| [OBS Control](mods/obs-control/README.md) | Control recording, streaming, and replays from your Pip-Boy. | [Mod ZIP](https://github.com/ethanfel/TTWVR-mods/releases/download/current/TTWVR-OBS-Control.zip) |
| [Personal VR Defaults](mods/personal-vr-defaults/README.md) | Press Y in VR Settings to restore your own preset. | [Mod ZIP](https://github.com/ethanfel/TTWVR-mods/releases/download/current/TTWVR-Personal-VR-Defaults.zip) |
| [Physical Canteen](mods/physical-canteen/README.md) | Drink from the Vault 13 canteen to save. | [Mod ZIP](https://github.com/ethanfel/TTWVR-mods/releases/download/current/TTWVR-Physical-Canteen.zip) |
| [Physical Lockpicking](mods/physical-lockpicking/README.md) | Use a bobby pin and screwdriver to pick locks with both hands. | [Mod ZIP](https://github.com/ethanfel/TTWVR-mods/releases/download/current/TTWVR-Physical-Lockpicking-Ready-to-Play.zip) · [Grab Doors patch](https://github.com/ethanfel/TTWVR-mods/releases/download/current/TTWVR-Physical-Lockpicking-Grab-Doors.zip) |
| [Physical Walking](mods/physical-walking/README.md) | Walk in place to move and vary your speed. | [Mod ZIP](https://github.com/ethanfel/TTWVR-mods/releases/download/current/TTWVR-Physical-Walking.zip) |
| [Readable Books](mods/readable-books/README.md) | Open books, turn pages, and learn skills in VR. | [Activator kit](https://github.com/ethanfel/TTWVR-mods/releases/download/current/TTWVR-Readable-Books-Kit.zip) |
| [RT Lighting Intensity](mods/rt-lighting-intensity/README.md) | Adjust RT brightness in VR. Optionally toggle RT by double-clap, set brightness per area with your hands, and keep road flares bright. | [Mod ZIP](https://github.com/ethanfel/TTWVR-mods/releases/download/current/TTWVR-RT-Lighting-Intensity.zip) |

Field Lights also has an [optional darker interiors ZIP](https://github.com/ethanfel/TTWVR-mods/releases/download/current/TTWVR-Field-Lights-Interiors.zip). For Readable Books, follow the guide to generate the installable mod from the kit.

## Graphics patches

These optional patches work with **TTWVR 1.2 and 1.1.9** and require **JIP LN NVSE**. The steps below use Mod Organizer 2 on Windows. You can use either patch or both.

### Virtual Desktop resolution flicker

If Virtual Desktop’s resolution percentage jumps between two values with **Frame Gen** on, `fillhalf 0` makes generated frames use the same output size as regular frames at your chosen resolution. [Download the VD frame size patch (ZIP)](assets/graphics-patches/TTWVR-VD-Frame-Size.zip?raw=1)

- **Edit** `FullSizeGeneratedFrames.txt` in `NVSE/user_defined_functions/TTWVRLocal`
- **Log message** `generated pictures drawn at the full size`

### Ray-traced light trails

If bright edges leave a trail when you move with **Ray Tracing** on, `rt alt 0` updates lighting for both eyes every frame. This can reduce the trail and may lower FPS. [Download the RT light trails patch (ZIP)](assets/graphics-patches/TTWVR-RT-Light-Trails.zip?raw=1)

- **Edit** `gr_TTWVR_RT_Every_Frame.txt` in `NVSE/Plugins/scripts`
- **Log message** `[rt] each eye lit every other frame: off - every frame`

### Install in Mod Organizer 2

1. Choose **Install a new mod from an archive**, select the ZIP, and tick the patch in MO2’s left pane.
2. In File Explorer, open **Documents → My Games → FalloutNV**. Confirm it contains `TTWVR.log`, then copy the folder path from the address bar. This also works if your Documents folder is in OneDrive.
3. In MO2, right-click the patch and choose **Open in Explorer**. Open the file listed for that patch above. Replace every `YOUR-FALLOUTNV-FOLDER` with the copied path, using forward slashes, and save. For example, `D:/OneDrive/Documents/My Games/FalloutNV`.
4. Launch TTWVR through MO2 with the relevant feature enabled. Open `TTWVR.log` and check for the message listed above.

The patch runs on each launch. To undo it, untick it in MO2 and restart the game.

## Tools

| Guide | What it does | Download |
| --- | --- | --- |
| [Holster Editor](tools/holster-editor/README.md) | Adjust holsters and equipment positions offline in a browser. | [Portable ZIP](https://github.com/ethanfel/TTWVR-mods/releases/download/current/TTWVR-Holster-Editor.zip) |
| [RT Spotlight](tools/rt-spotlight/README.md) | Test native spotlights in the ray-traced renderer. | [Probe ZIP](https://github.com/ethanfel/TTWVR-mods/releases/download/current/TTWVR-RT-Spotlight-Probe.zip) |

For the Linux setup and compatibility patches, see [TTWVR on Linux](https://github.com/ethanfel/ttwvr-linux).

Maintaining a controller add-on? See [Updating add-ons for Frame Gen](docs/frame-gen-controller-input.md).

## License

Original code in this collection is licensed under [GPL-3.0-only](LICENSE). Third-party assets and dependencies retain their respective licenses.
