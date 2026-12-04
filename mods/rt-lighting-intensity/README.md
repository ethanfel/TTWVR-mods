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
