# TTWVR Physical Canteen

Drink from the Vault 13 canteen in VR to save your game.

## Install

1. Install TTWVR 1.3.4 or 1.2, xNVSE, JIP LN NVSE and the Classic Pack for Fallout: New Vegas.
2. Install the [Physical Canteen release ZIP](https://github.com/ethanfel/TTWVR-mods/releases/download/current/TTWVR-Physical-Canteen.zip) with your mod manager. Let Physical Canteen win the grip file conflict with TTWVR. If you also use Alcohol, install the same revision of both add-ons. They share a DLL, so either can take priority.
3. Enable **TTWVRPhysicalCanteen.esp** and restart Fallout.

The 1.3.4-r1 ZIP contains the TTWVR 1.2 grip pack with the canteen pose added. Use it with Frame Gen on or off. For TTWVR 1.1.9, keep the 1.1.9-r2 canteen pack.

## Drink to save

Carry the original canteen. Assign **Vault 13 Canteen (Drink)** from Weapons to a holster. Draw with either hand, hold grip and tip the canteen to your mouth. Lower it upright between sips. Release grip to holster it.

## INI settings

Edit `Data/NVSE/Plugins/TTWVRPhysicalCanteen.ini` and restart Fallout.

```ini
[Drinking]
; 1 enables drunkenness and the cooldown. 0 saves on every sip.
Enabled=1
; Real minutes between saves and recovery time per sip.
CooldownMinutes=5
; 1 adds sway to the headset view. 0 keeps the horizon level.
ViewSway=1
; 1 adds double vision at levels 2 and 3. The images briefly draw closer at irregular intervals. Set to 0 to disable.
DoubleVision=1
```

The first sip while sober has no penalty. Extra sips gradually blur your vision, make gun sights drift, and rock the horizon from side to side. At stronger levels your avatar also sways at the waist. Your next save still unlocks on time.
