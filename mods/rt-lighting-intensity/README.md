# RT Lighting Intensity

Adjust the brightness of ray-traced lighting from the headset. The **RT Lighting** slider sits directly below **Ray Tracing** in **VR Settings**. It supports TTWVR 1.2 on Windows with xNVSE.

1. Install the ZIP in Mod Organizer 2 and enable the mod in your profile. [Download the mod ZIP](https://github.com/ethanfel/TTWVR-mods/releases/download/current/TTWVR-RT-Lighting-Intensity.zip)
2. Launch Fallout through MO2, open **VR Settings**, and turn on **Ray Tracing**.
3. Move **RT Lighting** left to dim the lighting or right to brighten it. The label shows the current value, for example **RT Lighting 65%**. Changes apply immediately and carry over to the next session.

The slider runs from 5% to 150% in steps of 5%. The stock gain is 100%. To enter an exact value, close Fallout and edit `NVSE/Plugins/TTWVRRTIntensity.ini` in the mod. For example, this sets the gain to 0.65.

```ini
[Lighting]
IntensityPercent=65
```

## Optional double-clap RT toggle

To switch ray tracing from the controllers and remember your choice by location, edit `NVSE/Plugins/TTWVRRTIntensity.ini` and restart Fallout. The feature ships disabled.

```ini
[AreaMap]
Enabled=1
```

During gameplay, release both grips and triggers. Start with your hands apart, bring the controllers close, separate them about 30 cm, then bring them close again within a second. They can stay clear of each other. A HUD message confirms **Ray tracing ON** or **OFF** and saves the choice. Clap twice again to reverse it.

On a return visit, the area uses your saved choice. Interiors can share a choice when their lighting settings and image space match. Outdoors, choices can carry to adjacent cells in the same worldspace. If nearby or matching areas disagree, the game uses your usual RT setting. The intensity slider sets the brightness whenever RT is on.

Choices are stored in `Documents/My Games/FalloutNV/TTWVR-RT-Areas.tsv`. When upgrading from the standalone **TTWVR RT Area Map** test, remove it from MO2. The merged slider reads the same map. Set `Enabled=0` and restart to return to slider-only operation.

### Set brightness with your hands

Set `HandGain=1` under `[AreaMap]` alongside `Enabled=1` and restart Fallout. When a double-clap turns RT on, hold both index triggers and reopen your hands to a comfortable gap of at least 30 cm. You can squeeze the triggers during the clap or immediately afterward. Keep the grip buttons released.

Pause briefly until **RT lighting ready** appears. This gap represents the current brightness. Move closer to dim or farther apart to brighten, about 5 percentage points per 2.5 cm. The light changes as you move. Hold the new gap steady for half a second to save, then release the triggers. Releasing early cancels the preview.

The saved percentage returns on your next visit. Similar areas can inherit it when recorded choices agree. Areas without a matching gain use the regular slider setting.

## Keep road flares bright

Set `KeepFlareBrightness=1` under `[Lighting]` and restart Fallout. With Field Lights installed, this targets the R-3 flare's brightness at 100% room gain, including when a saved area or the hand gesture changes the slider. It adjusts the flare's RGB in the RT lamp list for both held and dropped flares. The flare's radius, color balance, and Fallout's light calculations stay the same.

The target applies to the flare's contribution to lighting. Nearby lamps, exposure, fog, and tone mapping can still affect how bright a wall looks. The slider log reports how many flare sources reached the RT helper.
